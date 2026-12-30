/* 
 * File:   qdisk.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 11. února 2016, 18:03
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

#ifdef WINDOWS
#define COMPILE_FOR_EMULATOR
#undef COMPILE_FOR_UNICARD
#undef FS_LAYER_FATFS
#elif LINUX
#define COMPILE_FOR_EMULATOR
#undef COMPILE_FOR_UNICARD
#undef FS_LAYER_FATFS
#else
#undef COMPILE_FOR_EMULATOR
#define COMPILE_FOR_UNICARD
#define FS_LAYER_FATFS
#endif


//#define DBGLEVEL        ( DBGNON /* | DBGERR | DBGWAR | DBGINF */ )
//#define DBGLEVEL        ( DBGNON | DBGERR | DBGWAR | DBGINF )
#include "debug.h"

#include "../fs_layer.h"

#include "qdisk.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"


#ifdef COMPILE_FOR_UNICARD
#include "hal.h"
#include "monitor.h"
#include "mzint.h"

/** @brief Otevření souboru obrazu nebo MZF (build firmwaru Unicard: FS_LAYER_FOPEN()). */
#define QDISK_FOPEN( fh, path, mode ) FS_LAYER_FOPEN ( fh, path, mode )
/** @brief Zkouška existence a práva zápisu (build firmwaru Unicard: beze změny). */
#define QDISK_ACCESS( path, mode ) baseui_tools_file_access ( path, mode )
#else
#include "mzarch/mzarch_config.h"
#include "replay.h"                 /* režim historie: řez při zápisu virtuálního QD */
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <glib.h>

// Lokalizace
#include "i18n.h"

#include "cfgmain.h"
#include "unicard/unicard.h"
#include "baseui/baseui.h"

/* generic_driver migrace (qdisk-rewrite, Faze 1) */
#include "libs/generic_driver/memory_driver.h"
#include "generic_driver/file_driver.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "debugger/trace/hwlog.h"
#endif
#include "baseui/baseui_filechooser.h"
#include "media_writes.h"
#include "qdisk_request.h"
#include "libs/mzf/mzf.h"
#include "libs/qd/qd.h"
#include "libs/qd/qd_qdf.h"
#include "libs/qd/qd_mzq.h"
#include "hw-generic/gdg/gdgclk.h"
#include "hw-generic/gdg/gdg.h"     /* gdg_get_total_ticks(): čas zápisu do stopy QDF */
#include "qdisk_cli.h"
#include "../mediafile/mediafile_writer.h"
#include "recent_media/recent_media.h"
#include "media_unsaved.h"
#include <glib/gstdio.h>

/**
 * @brief Otevře soubor s cestou v UTF-8 (g_fopen()), návratový kód jako FS_LAYER_FOPEN().
 *
 * Cesty z UI, příkazové řádky, INI a MCP jsou v UTF-8. FS_LAYER_FOPEN()
 * (baseui_tools_file_open()) převádí cestu do kódové stránky ANSI, ale CRT
 * má po i18n_init() locale s UTF-8, takže cesta s diakritikou se na
 * Windows neotevřela. g_fopen() převede cestu do UTF-16.
 *
 * @param fh Proměnná FILE* (lvalue), do které se uloží otevřený soubor (NULL při chybě).
 * @param path Cesta v UTF-8.
 * @param mode Režim fopen() (FS_LAYER_FMODE_RO / _RW / _W).
 * @return FS_LAYER_FR_OK, nebo FS_LAYER_DISK_ERR (errno nastaví CRT).
 */
#define QDISK_FOPEN( fh, path, mode ) ( ( NULL != ( ( fh ) = g_fopen ( ( path ), ( mode ) ) ) ) ? FS_LAYER_FR_OK : FS_LAYER_DISK_ERR )

/**
 * @brief Zkouška existence (F_OK) nebo práva zápisu (W_OK) s cestou v UTF-8 (g_access()).
 *
 * baseui_tools_file_access() převádí cestu do kódové stránky ANSI: po
 * i18n_init() se obraz s diakritikou v cestě tvářil jako chráněný proti
 * zápisu.
 *
 * @param path Cesta v UTF-8.
 * @param mode F_OK nebo W_OK.
 * @return 0 = platí, -1 = neplatí (errno).
 */
#define QDISK_ACCESS( path, mode ) g_access ( ( path ), ( mode ) )

#define ui_qdisk_set_std_path( x ) {g_free( g_qdisk.ui_std_filepath ); g_qdisk.ui_std_filepath = (x) ? g_strdup( x ) : g_strdup( "" );}
#define ui_qdisk_set_virt_path( x ) {g_free( g_qdisk.ui_virt_filepath ); g_qdisk.ui_virt_filepath = (x) ? g_strdup( x ) : g_strdup( "" );}

#endif


st_QDISK g_qdisk;

CFGELM *g_elm_std_fp;
CFGELM *g_elm_virt_fp;
CFGELM *g_elm_wrprt;
#ifdef COMPILE_FOR_EMULATOR
/** CFGELM pro `mz1f11_storage_mode` (TEXT: "cached"|"direct"|"discard"). Faze 3. */
CFGELM *g_elm_storage_mode;
#endif


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Parsuj string z INI na hodnotu en_QDISK_STORAGE_MODE.
 *
 * Akceptuje "direct", "discard" a vše ostatní (vč. NULL / prázdného / neznámé
 * hodnoty) je interpretováno jako CACHED (= bezpečný default).
 *
 * @param s Vstupní string (smí být NULL).
 * @return Odpovídající hodnota en_QDISK_STORAGE_MODE.
 */
static en_QDISK_STORAGE_MODE qdisk_parse_storage_mode ( const char *s ) {
    if ( s == NULL ) return QDISK_STORAGE_CACHED;
    if ( 0 == strcmp ( s, "direct" ) )  return QDISK_STORAGE_DIRECT;
    if ( 0 == strcmp ( s, "discard" ) ) return QDISK_STORAGE_DISCARD;
    return QDISK_STORAGE_CACHED;
}

/**
 * @brief Vrať kanonický INI string pro daný en_QDISK_STORAGE_MODE.
 *
 * Inverzní operace k qdisk_parse_storage_mode(). Pro neznámou hodnotu vrací
 * "cached" (bezpečný fallback).
 *
 * @param m Hodnota enum.
 * @return Konstantní string ("cached" / "direct" / "discard"). Nikdy NULL.
 */
static const char *qdisk_storage_mode_to_string ( en_QDISK_STORAGE_MODE m ) {
    switch ( m ) {
        case QDISK_STORAGE_DIRECT:  return "direct";
        case QDISK_STORAGE_DISCARD: return "discard";
        case QDISK_STORAGE_CACHED:
        default:                    return "cached";
    };
}
#endif


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Zapomene původ obrazu (soubor, přehrání vstupů) a uvolní identitu souboru.
 *
 * Volá se při zavření obrazu a před nasazením nového. Obnovovací kopii
 * z neúspěšného uložení (`rescue`) zapomene: patří dosavadnímu obrazu
 * a uložení jiného obrazu ji nesmí použít ani smazat. Soubor kopie zůstane
 * na disku (zachráněná data), jeho cesta jde na stderr.
 *
 * @post `file_backed` = 0, `replay_image` = 0, `fileid` je prázdná, `fileprint` neplatný,
 *       `rescue` je nulová, `track` = 0 a stav stopy nulový.
 */
static void qdisk_image_origin_clear ( void ) {
    g_qdisk.file_backed = 0;
    g_qdisk.replay_image = 0;
    memset ( &g_qdisk.external_profile, 0, sizeof ( g_qdisk.external_profile ) );
    g_clear_pointer ( &g_qdisk.external_container, g_free );
    g_qdisk.external_readonly = 0;
    /* režim stopy patří médiu (qd_track_setup() ho nastaví při vložení) */
    g_qdisk.track = 0;
    g_qdisk.track_base = 0;
    g_qdisk.track_len = 0;
    memset ( &g_qdisk.tio, 0x00, sizeof ( g_qdisk.tio ) );
    fdc_fileid_clear ( &g_qdisk.fileid );
    memset ( &g_qdisk.fileprint, 0x00, sizeof ( g_qdisk.fileprint ) );
    if ( generic_driver_rescue_path ( &g_qdisk.rescue ) ) {
        fprintf ( stderr, "qdisk: the complete copy of the Quick Disk image from the last failed save stays in '%s'\n",
                  generic_driver_rescue_path ( &g_qdisk.rescue ) );
    };
    generic_driver_rescue_forget ( &g_qdisk.rescue );
}

/**
 * @brief Velikost média vloženého v mechanice (bajty v handleru).
 * @param q Mechanika.
 * @return Velikost; 0 bez platného handleru nebo při chybě.
 */
static uint32_t qd_medium_size ( st_QDISK *q ) {
    if ( !q->handler_valid ) return 0;
    if ( q->handler.type == HANDLER_TYPE_MEMORY ) {
        const st_HANDLER_MEMSPC *ms = &q->handler.spec.memspec;
        return ( ms->ptr && ( ms->size <= G_MAXUINT32 ) ) ? ( uint32_t ) ms->size : 0;
    };
    FILE *fh = q->handler.spec.filespec.fh;
    if ( !fh ) return 0;
    fflush ( fh );
    if ( 0 != fseek ( fh, 0, SEEK_END ) ) return 0;
    long len = ftell ( fh );
    return ( ( len > 0 ) && ( ( unsigned long ) len <= G_MAXUINT32 ) ) ? ( uint32_t ) len : 0;
}


/**
 * @brief Nastaví režim stopy podle obsahu právě vloženého média (etapa E4b qd-lib).
 *
 * Médium, které začíná hlavičkou QDF (qd_detect_format()) a je delší než
 * ona, je stopa: hlava jede po bajtech za hlavičkou, konec média je konec
 * souboru (st_QDISK::track). Jinak je to MZQ jako dřív. Volá se po každém
 * vložení obrazu do kterékoli mechaniky (soubor, paměť, karta Unicard,
 * přehrání vstupů), takže formát vždy plyne z obsahu, ne z přípony.
 * Stav vysílače a přijímače stopy se vynuluje.
 * @param q Mechanika s právě vloženým obrazem (handler_valid != 0), jinak se jen vynuluje.
 * @post track, track_base, track_len odpovídají obsahu; tio je nulové.
 */
static void qd_track_setup ( st_QDISK *q ) {
    q->track = 0;
    q->track_base = 0;
    q->track_len = 0;
    memset ( &q->tio, 0x00, sizeof ( q->tio ) );
    uint32_t size = qd_medium_size ( q );
    if ( size <= QD_QDF_HEADER_SIZE ) return;
    uint8_t head[ QD_QDF_HEADER_SIZE ];
    if ( EXIT_SUCCESS != generic_driver_read ( &q->handler, 0, head, sizeof ( head ) ) ) return;
    if ( QD_FORMAT_QDF != qd_detect_format ( head, sizeof ( head ) ) ) return;
    q->track = 1;
    q->track_base = QD_QDF_HEADER_SIZE;
    q->track_len = size - QD_QDF_HEADER_SIZE;
}
#endif


char** qdisk_virt_list_files ( const char *dirpath, const char *saved, unsigned *count ) {

    *count = 0;

    FS_LAYER_DIR_HANDLE *dh = FS_LAYER_DIR_OPEN ( (char*) dirpath );
    if ( dh == NULL ) return NULL;

    GPtrArray *names = g_ptr_array_new_with_free_func ( g_free );
    FS_LAYER_DIR_ITEM *ditem;
    while ( ( ditem = FS_LAYER_DIR_READ ( dh ) ) != NULL ) {
        const char *fname = FS_LAYER_DITEM_GET_NAME ( ditem );
        size_t len = strlen ( fname );
        if ( ( len > 4 ) && ( 0 == strcasecmp ( &fname [ len - 4 ], ".mzf" ) ) && FS_LAYER_DITEM_IS_FILE ( (char*) dirpath, ditem ) ) {
            g_ptr_array_add ( names, g_strdup ( fname ) );
        };
    };
    FS_LAYER_DIR_CLOSE ( dh );
    g_ptr_array_sort ( names, baseui_tools_name_sort );

    /* Právě uložený soubor na konec; systém bez rozlišení velikosti písmen
     * mohl ponechat jméno v podobě, v jaké tam už bylo. */
    char *last = NULL;
    for ( int exact = 1; ( exact >= 0 ) && saved && saved[0] && !last; exact-- ) {
        for ( guint i = 0; i < names->len; i++ ) {
            const char *n = (const char*) g_ptr_array_index ( names, i );
            if ( 0 == ( exact ? strcmp ( n, saved ) : baseui_tools_name_casecmp ( n, saved ) ) ) {
                last = g_strdup ( n );
                g_ptr_array_remove_index ( names, i );
                break;
            };
        };
    };

    guint max = QDISK_VIRT_MAX_FILES - ( last ? 1 : 0 );
    if ( names->len > max ) g_ptr_array_set_size ( names, (gint) max );
    if ( last ) g_ptr_array_add ( names, last );

    *count = names->len;
    g_ptr_array_add ( names, NULL );
    return (char**) g_ptr_array_free ( names, FALSE );
}


uint8_t qdisk_virt_scan_directory ( void ) {

    char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );

    if ( strlen ( dirpath ) == 0 ) {
        return 0x00;
    };

    unsigned count;
    char **names = qdisk_virt_list_files ( dirpath, NULL, &count );
    if ( names == NULL ) {
        baseui_error ( "Can't open dir '%s': %s", dirpath, FS_LAYER_GET_ERROR_MESSAGE ( ) );
        return 0x00;
    };
    g_strfreev ( names );

    return (uint8_t) count;
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Jméno rozpracovaného souboru virtuálního Quick Disku (bez adresáře), NULL = nic se neukládá.
 *
 * Nastaví ho qdisk_virt_temp_open(), převezme qdisk_virt_temp_finish();
 * jinak soubor s tímto jménem smaže qdisk_virt_close_mzf(). Jen emulační
 * vlákno nebo zásah device_request (jako g_qdisk.mzf_fp).
 */
static char *s_virt_temp_name = NULL;
/** @brief Adresář, ve kterém s_virt_temp_name leží (cesta disku se mezitím může v nastavení změnit). */
static char *s_virt_temp_dir = NULL;
/** @brief Cílové jméno posledního neúspěšného uložení, už ohlášené (monitor ROM uložení sám několikrát opakuje); prázdné po úspěchu. */
static char s_virt_failed_name[sizeof ( ( (st_QDISK*) 0 )->virt_saved_filename )] = "";
#endif


/**
 * @brief Zavře otevřený soubor MZF virtuálního Quick Disku.
 *
 * Rozpracované uložení, které nedokončil qdisk_virt_temp_finish()
 * (vysunutí disku, vypnutí motoru, reset, ukončení), tím končí a jeho
 * neúplný dočasný soubor se smaže. Bez otevřeného souboru nic nedělá.
 *
 * @post g_qdisk.mzf_fp je NULL.
 */
void qdisk_virt_close_mzf ( ) {
    if ( g_qdisk.mzf_fp != NULL ) {
        FS_LAYER_FSYNC ( g_qdisk.mzf_fp );
        FS_LAYER_FCLOSE ( g_qdisk.mzf_fp );
        g_qdisk.mzf_fp = NULL;
    };
#ifdef COMPILE_FOR_EMULATOR
    if ( s_virt_temp_name != NULL ) {
        char *path = g_build_filename ( s_virt_temp_dir, s_virt_temp_name, NULL );
        if ( 0 != g_remove ( path ) ) {
            DBGPRINTF ( DBGERR, "remove() error\n" );
        };
        g_free ( path );
        g_clear_pointer ( &s_virt_temp_name, g_free );
        g_clear_pointer ( &s_virt_temp_dir, g_free );
    };
#endif
}


/**
 * @brief Založí dočasný soubor pro ukládaný MZF a otevře ho do g_qdisk.mzf_fp.
 *
 * V emulátoru výhradně nový soubor s jedinečným jménem (g_mkstemp_full(),
 * O_EXCL); build firmwaru Unicard otevře pevné jméno. Nezdar ohlásí
 * baseui_error() (jen emulátor).
 *
 * @param dirpath Adresář virtuálního disku (UTF-8).
 * @return true = otevřeno pro zápis i čtení, false = chyba (mzf_fp je NULL).
 * @pre Předchozí soubor je zavřený (qdisk_virt_close_mzf()).
 */
static bool qdisk_virt_temp_open ( const char *dirpath ) {
#ifdef COMPILE_FOR_EMULATOR
    char *path = g_build_filename ( dirpath, QDISK_VIRT_TEMP_FNAME, NULL );
#ifdef _WIN32
    int fd = g_mkstemp_full ( path, O_RDWR | O_BINARY, 0666 );
#else
    int fd = g_mkstemp_full ( path, O_RDWR, 0666 );
#endif
    g_qdisk.mzf_fp = ( fd >= 0 ) ? fdopen ( fd, FS_LAYER_FMODE_W ) : NULL;
    if ( g_qdisk.mzf_fp == NULL ) {
        int err = errno;
        if ( fd >= 0 ) {
            close ( fd );
            g_remove ( path );
        };
        DBGPRINTF ( DBGERR, "fopen()\n" );
        baseui_error ( "Can't create open file '%s': %s", path, strerror ( err ) );
    } else {
        s_virt_temp_name = g_path_get_basename ( path );
        s_virt_temp_dir = g_strdup ( dirpath );
    };
    g_free ( path );
#else
    const char *path = baseui_tools_build_filepath ( dirpath, QDISK_VIRT_TEMP_FNAME );
    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( g_qdisk.mzf_fp, (char*) path, FS_LAYER_FMODE_W ) ) {
        DBGPRINTF ( DBGERR, "fopen()\n" );
        g_qdisk.mzf_fp = NULL;
    };
    baseui_tools_free_filepath ( path );
#endif
    return g_qdisk.mzf_fp != NULL;
}


/**
 * @brief Dokončí uložení: zavře dočasný soubor a dá mu jméno g_qdisk.virt_saved_filename.
 *
 * Soubor stejného jména nahradí. Když přejmenování selže (jméno z počítače
 * obsahuje znak, který systém nedovolí), dočasný soubor se smaže a emulátor
 * to ohlásí, u opakovaných pokusů se stejným jménem jen jednou. SIO chybu
 * počítači předat neumí, monitor ROM ji pozná kontrolním čtením.
 * Přejmenovává se v adresáři, ve kterém dočasný soubor vznikl.
 *
 * @pre Celý soubor je zapsaný, virt_saved_filename obsahuje cílové jméno.
 * @post g_qdisk.mzf_fp je NULL, žádné uložení není rozpracované.
 */
static void qdisk_virt_temp_finish ( void ) {
#ifdef COMPILE_FOR_EMULATOR
    /* převzít jméno, aby zavření soubor nesmazalo */
    char *name = g_steal_pointer ( &s_virt_temp_name );
    char *dirpath = g_steal_pointer ( &s_virt_temp_dir );
    qdisk_virt_close_mzf ( );
    if ( name == NULL ) return; /* založení souboru selhalo, už ohlášeno */
    if ( 0 != baseui_tools_file_rename ( dirpath, name, g_qdisk.virt_saved_filename ) ) {
        int err = errno;
        DBGPRINTF ( DBGERR, "rename() error\n" );
        char *path = g_build_filename ( dirpath, name, NULL );
        ( void ) g_remove ( path );
        g_free ( path );
        if ( 0 != strcmp ( s_virt_failed_name, g_qdisk.virt_saved_filename ) ) {
            g_strlcpy ( s_virt_failed_name, g_qdisk.virt_saved_filename, sizeof ( s_virt_failed_name ) );
            baseui_show_error_message ( _ ( "Can't save the file on the virtual Quick Disk as '%s': %s" ),
                                        g_qdisk.virt_saved_filename, strerror ( err ) );
        };
    } else {
        s_virt_failed_name[0] = 0x00;
    };
    g_free ( name );
    g_free ( dirpath );
#else
    qdisk_virt_close_mzf ( );
    if ( 0 != baseui_tools_file_rename ( cfgelement_get_text_value ( g_elm_virt_fp ), QDISK_VIRT_TEMP_FNAME, g_qdisk.virt_saved_filename ) ) {
        DBGPRINTF ( DBGERR, "rename() error\n" );
    };
#endif
}


void qdisk_virt_open_mzf_for_read ( const char *dirpath, const char *filename ) {
    const char *filepath = baseui_tools_build_filepath ( dirpath, filename );
    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( g_qdisk.mzf_fp, (char*) filepath, FS_LAYER_FMODE_RW ) ) {
        DBGPRINTF ( DBGERR, "fopen()\n" );
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't create open file '%s': %s", filepath, strerror ( errno ) );
#endif
    };
    baseui_tools_free_filepath ( filepath );
}


_Static_assert ( sizeof ( ( (st_QDISK*) 0 )->virt_hdr ) == QD_HEADER_SIZE, "virt_hdr must hold a QD file header" );


/**
 * @brief Převede hlavičku otevřeného souboru MZF na hlavičku souboru QD (virtuální režim).
 *
 * Čte prvních 128 B souboru g_qdisk.mzf_fp od začátku a výsledek (64 B)
 * uloží do g_qdisk.virt_hdr. Převod dělá knihovna qd
 * (qd_file_header_from_mzf() bez změny typu, qd_file_header_encode()):
 * typ a jméno 17 B beze změny, bajty 12h a 13h nuly, velikost, adresy,
 * prvních 38 B komentáře. Chybějící bajty krátkého souboru jsou nuly
 * (chyba se zapíše do ladicího výpisu); bez otevřeného souboru jsou nuly
 * všechny.
 *
 * Vedlejší efekt: pozice v souboru je za přečtenými bajty; tělo čte
 * qdisk_virt_prepare_mzf_body() od pevného offsetu.
 */
static void qdisk_virt_load_header ( void ) {
    uint8_t raw[MZF_HEADER_SIZE];
    memset ( raw, 0x00, sizeof ( raw ) );
    if ( g_qdisk.mzf_fp != NULL ) {
        unsigned int readlen = 0;
        if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( g_qdisk.mzf_fp, 0 ) ) {
            DBGPRINTF ( DBGERR, "fseek() error\n" );
        } else {
            FS_LAYER_FREAD ( g_qdisk.mzf_fp, raw, sizeof ( raw ), &readlen );
            if ( sizeof ( raw ) != readlen ) {
                DBGPRINTF ( DBGERR, "fread() error\n" );
            };
        };
    };
    st_MZF_HEADER mzfhdr;
    st_QD_FILE_HEADER hdr;
    memcpy ( &mzfhdr, raw, sizeof ( mzfhdr ) );
    mzf_header_swap_endianity ( &mzfhdr );
    qd_file_header_from_mzf ( &mzfhdr, QD_CONV_PLAIN, &hdr );
    qd_file_header_encode ( &hdr, g_qdisk.virt_hdr );
}


/**
 * @brief Zapíše hlavičku MZF z přijaté hlavičky souboru QD (virtuální režim).
 *
 * Převod g_qdisk.virt_hdr (64 B od počítače) knihovnou qd
 * (qd_file_header_decode(), qd_file_header_to_mzf()): typ a jméno 17 B,
 * velikost, adresy, 38 B komentáře, zbytek hlavičky MZF nuly; bajty 12h
 * a 13h se do MZF nepřenesou. Zapíše 128 B od začátku souboru
 * g_qdisk.mzf_fp; za nimi následuje tělo.
 */
static void qdisk_virt_store_header ( void ) {
    st_QD_FILE_HEADER hdr;
    st_MZF_HEADER mzfhdr;
    unsigned len;
    qd_file_header_decode ( g_qdisk.virt_hdr, &hdr );
    qd_file_header_to_mzf ( &hdr, &mzfhdr );
    mzf_header_swap_endianity ( &mzfhdr );
    if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( g_qdisk.mzf_fp, 0 ) ) {
        DBGPRINTF ( DBGERR, "fseek() error\n" );
    };
    if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( g_qdisk.mzf_fp, (uint8_t*) &mzfhdr, sizeof ( mzfhdr ), &len ) ) {
        DBGPRINTF ( DBGERR, "fwrite() error\n" );
    };
}


void qdisk_virt_prepare_mzf_head ( void ) {

    qdisk_virt_close_mzf ( );

    char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );

    /* Po uložení souboru následuje kontrolní čtení: uložený soubor musí být
     * přečtený jako poslední, ať je v pořadí jmen kdekoli. */
    unsigned count;
    char **names = qdisk_virt_list_files ( dirpath, g_qdisk.virt_saved_filename, &count );
    if ( names == NULL ) {
        baseui_error ( "Can't open dir '%s': %s", dirpath, FS_LAYER_GET_ERROR_MESSAGE ( ) );
        return;
    };
    if ( g_qdisk.virt_file_num < count ) qdisk_virt_open_mzf_for_read ( dirpath, names[g_qdisk.virt_file_num] );
    g_strfreev ( names );

    if ( g_qdisk.mzf_fp == NULL ) {
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't prepare MZF file num '%d'", g_qdisk.virt_file_num );
#endif        
    }

    qdisk_virt_load_header ( );
}


void qdisk_virt_prepare_mzf_body ( void ) {

    g_qdisk.virt_mzfbody_size = 0;

    if ( g_qdisk.mzf_fp == NULL ) {
        return;
    };

    /* precteme fsize z mzf */
    if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( g_qdisk.mzf_fp, 18 ) ) {
        DBGPRINTF ( DBGERR, "fseek() error\n" );
        return;
    };

    unsigned int readlen;
    uint8_t rbuf;

    FS_LAYER_FREAD ( g_qdisk.mzf_fp, &rbuf, 1, &readlen );
    if ( 1 != readlen ) {
        DBGPRINTF ( DBGERR, "fread() error\n" );
        g_qdisk.virt_mzfbody_size = 0;
        return;
    };

    g_qdisk.virt_mzfbody_size = rbuf;

    FS_LAYER_FREAD ( g_qdisk.mzf_fp, &rbuf, 1, &readlen );
    if ( 1 != readlen ) {
        DBGPRINTF ( DBGERR, "fread() error\n" );
        g_qdisk.virt_mzfbody_size = 0;
        return;
    };

    g_qdisk.virt_mzfbody_size |= rbuf << 8;

    /* nastavime se na pozici mzf body */
    if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( g_qdisk.mzf_fp, 0x80 ) ) {
        DBGPRINTF ( DBGERR, "fseek() error\n" );
        g_qdisk.virt_mzfbody_size = 0;
        return;
    };
}


/**
 * @brief Hlava mechaniky na začátek obrazu (konec čtení nebo zápisu, vypnutí motoru).
 *
 * Virtuální mechanika (jen hlavní, g_qdisk) navíc zavře rozpracovaný soubor
 * MZF a začne znovu hlavičkou disku.
 * @param q Mechanika (g_qdisk nebo druhá mechanika s_qdisk_aux).
 */
static void qd_drive_reset ( st_QDISK *q ) {
    q->image_position = 0;
    q->status |= QDSTS_HEAD_HOME;
    if ( q->type == QDISK_TYPE_VIRTUAL ) {
        /* virtuální režim má jen hlavní mechanika (pomocné funkce pracují s g_qdisk) */
        qdisk_virt_close_mzf ( );
        q->virt_status = QDISK_VRTSTS_QDHEADER;
        q->virt_files_count = 0;
        q->virt_file_num = 0;
    };
}


void qdisk_drive_reset ( void ) {
    qd_drive_reset ( &g_qdisk );
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Druhá mechanika Quick Disk zapojená zařízením (qdisk_aux_open()).
 *
 * Stejný model SIO a média jako g_qdisk, vždy typ UNICARD s obrazem v režimu
 * DIRECT (zápis rovnou do souboru), nikdy virtuální; cesta se nikam do INI
 * nezapisuje. Invariant: `handler_valid` != 0 právě když je obraz otevřený
 * a `status` má QDSTS_IMG_READY; jinak je mechanika prázdná (porty
 * zařízení nedekóduje, qdisk_aux_is_ready()). Vlastní ji qdisk.c.
 */
static st_QDISK s_qdisk_aux;


/**
 * @brief Vypnutí motoru: uloží obraz mechaniky.
 *
 * Hlavní mechanika: qdisk_sync_drive() (cached se zapíše do souboru).
 * Druhá mechanika (DIRECT): fflush() souboru, aby ho šlo číst zvenku.
 * @param q Mechanika.
 */
static void qd_motor_off_sync ( st_QDISK *q ) {
    if ( q == &g_qdisk ) {
        ( void ) qdisk_sync_drive ( );
    } else if ( q->handler_valid && ( q->handler.type != HANDLER_TYPE_MEMORY ) && q->handler.spec.filespec.fh ) {
        fflush ( q->handler.spec.filespec.fh );
    };
}


/**
 * @brief Zápis bajtu na médium mechaniky (záznam vstupů, osa historie).
 *
 * Hlavní mechanika: počitadlo zápisů na média (MEDIA_WRITES_NOTE(), checkpoint
 * záznamu vstupů). Druhá mechanika má obraz na SD karty zařízení, který
 * snapshot nenese: osa historie končí (replay_hist_note_cut(), řez
 * `unicard_sd`, jako RAM disk karty).
 * @param q Mechanika.
 */
static void qd_note_write ( st_QDISK *q ) {
    if ( q == &g_qdisk ) {
        MEDIA_WRITES_NOTE ( );
    } else {
        replay_hist_note_cut ( "unicard_sd" );
    };
}


/**
 * @brief Hlavní mechanika zavřela nebo vložila obraz: nová generace média Quick Disk.
 *
 * Volá se z míst, kterými projde každá změna obrazu hlavní mechaniky:
 * qdisk_close() (vysunutí, výměna, odpojení, změna typu a režimu, karta
 * Unicard, ukončení), qdisk_umount_keep_cfg() (replay, snapshot se změnou
 * typu), úspěšná vložení ze souboru i z paměti a ztráta obrazu při
 * převodu na DISCARD. Souhlas se zahozením změn (media_unsaved.h) pak
 * platí jen pro vložení, které dialog ukázal, i pro tutéž cestu nebo pevný
 * odkaz na týž soubor. Zápis na médium generaci nemění; druhá mechanika
 * karty (s_qdisk_aux) dialog neužívá a generaci nemá.
 */
static void qd_note_medium_change ( void ) {
    media_unsaved_generation_bump ( MEDIA_UNSAVED_KIND_QD, 0 );
}
#endif


/* Faze 4: staticky helper qdisk_flush_image_to_file() byl prepsan jako verejne
 * API qdisk_sync_drive() (viz konec souboru). Zustavajici volajici (qdisk_close
 * + motor-off vetev v qdisk_write_byte) volaji rovnou qdisk_sync_drive(). */


/**
 * @brief Zavře obraz hlavní mechaniky; s @p save předtím uloží změny.
 *
 * Společné tělo qdisk_close() (vysunutí, výměna, odpojení, změna typu
 * a režimu, karta Unicard: @p save = 1) a qdisk_release() (ukončení
 * emulátoru: @p save = 0, změny uložila příprava ukončení,
 * media_exit_prepare()). Pracuje jen s připojenou mechanikou (obraz
 * nasazený u odpojené zavře qdisk_umount_keep_cfg()).
 *
 * @param save 1 = před zavřením qdisk_sync_drive(); 0 = jen uvolnit (kopii
 *             v paměti zahodit bez pokusu o zápis, obnovovací kopii jen
 *             zapomenout). Ve firmwaru karty (bez COMPILE_FOR_EMULATOR) se
 *             nepoužívá.
 */
static void qdisk_close_internal ( int save ) {
#ifndef COMPILE_FOR_EMULATOR
    ( void ) save;
#endif
    if ( g_qdisk.connected == QDISK_CONNECTED ) {
        if ( g_qdisk.status & QDSTS_IMG_READY ) {

            if ( ( g_qdisk.type == QDISK_TYPE_IMAGE ) || ( g_qdisk.type == QDISK_TYPE_UNICARD ) ) {
                /* standard image */
#ifdef COMPILE_FOR_EMULATOR
                if ( g_qdisk.handler_valid ) {
                    /* Cesta přes generic_driver. Před close flushne případné
                     * dirty memory buffer zpět do souboru, jinak by se RAM
                     * změny po unmount ztratily. Konsolidace přes veřejné
                     * sync API (Faze 4). Při ukončení (save = 0) uložila
                     * změny už příprava ukončení; uvolnění nesmí znovu
                     * otevřít možná neúplný originál ani smazat kopii. */
                    if ( save ) ( void ) qdisk_sync_drive ( );
                    generic_driver_close ( &g_qdisk.handler );
                    g_qdisk.handler_valid = 0;
                    g_qdisk.filename[0] = 0x00;
                    qdisk_image_origin_clear ( );
                    /* Faze 2: reset 3-state R/O polí (handler je pryč, fs/effective
                     * nedává smysl udržovat; user_readonly se obnoví z CFGELM
                     * při dalším mount). */
                    g_qdisk.user_readonly = 0;
                    g_qdisk.fs_readonly = 0;
                    g_qdisk.shared_readonly = 0;
                    g_qdisk.readonly = 0;
                    /* Faze 3: storage_mode se přepočte při příštím mount z
                     * CFGELM. Reset na CACHED (= default) je bezpečný - žádný
                     * další kód by ho neměl číst mezi close a open. */
                    g_qdisk.storage_mode = QDISK_STORAGE_CACHED;
                };
#else
                /* UC FW build - FS_LAYER cesta nad FATFS. Generic_driver
                 * není v UC FW dostupný. */
                if ( g_qdisk.image_fp != NULL ) {
                    if ( FS_LAYER_FR_OK != FS_LAYER_FSYNC ( g_qdisk.image_fp ) ) {
                        DBGPRINTF ( DBGERR, "fsync()\n" );
                    };
                    FS_LAYER_FCLOSE ( g_qdisk.image_fp );
                    g_qdisk.image_fp = NULL;
                };
#endif

            } else {
                /* virtual qdisk */
                qdisk_virt_close_mzf ( );
            };

            g_qdisk.status &= ~QDSTS_IMG_READY;
#ifdef COMPILE_FOR_EMULATOR
            /* ochrana po přehrání patří médiu, které tu končí (virtuální
             * Quick Disk `readonly` jinak nenuluje) */
            if ( g_qdisk.replay_protect ) {
                g_qdisk.replay_protect = 0;
                g_qdisk.readonly = 0;
            };
            /* médium zavřené: dřívější souhlas se zahozením neplatí */
            qd_note_medium_change ( );
#endif
        };
    };
}


void qdisk_close ( void ) {
    qdisk_close_internal ( 1 );
}


#ifdef COMPILE_FOR_EMULATOR
void qdisk_release ( void ) {
    qdisk_close_internal ( 0 );
}
#endif

void qdisk_create_image ( char *filename ) {
    ( void ) qdisk_create_image_kind ( filename, QDISK_NEW_MZQ_BLANK );
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Zjistí, jestli soubor nesmí přepsat nový obraz ani kopie obrazu.
 *
 * Soubor vloženého obrazu se nepřepisuje: mechanika ho drží (DIRECT) nebo
 * do něj ukládá změny; patří do Save / Sync. Stejně soubor, do kterého
 * zapisuje jiné médium (jeden zapisovatel na soubor, mediafile_writer.h):
 * FDD, RAM disk nebo druhá mechanika karty. Přepsání by médiu soubor
 * zkrátilo pod rukama (DIRECT) nebo by médium dál psalo do nahrazeného
 * souboru (g_file_set_contents() nahrazuje přejmenováním).
 *
 * @param path Cesta v UTF-8.
 * @return NULL = soubor smí vzniknout nebo se přepsat; jinak anglický popis
 *         důvodu (g_free()).
 * @pre Emu vlákno (stav médií se čte bez zámku).
 */
static char* qdisk_file_in_use_text ( const char *path ) {
    st_FDC_FILEID tid;
    memset ( &tid, 0x00, sizeof ( tid ) );
    fdc_fileid_init ( &tid, path );
    int same = g_qdisk.file_backed && fdc_fileid_same ( &g_qdisk.fileid, &tid );
    const char *who = mediafile_writer_find ( &tid, MEDIAFILE_SUBSYS_QDISK );
    if ( !who && s_qdisk_aux.handler_valid && ( s_qdisk_aux.storage_mode != QDISK_STORAGE_DISCARD )
         && fdc_fileid_same ( &s_qdisk_aux.fileid, &tid ) ) {
        who = "the second Quick Disk drive of the card";
    };
    fdc_fileid_clear ( &tid );
    if ( same ) return g_strdup ( "the file is the inserted Quick Disk image" );
    if ( who ) return g_strdup_printf ( "the file is used by another medium (%s)", who );
    return NULL;
}
#endif


int qdisk_create_image_kind ( const char *filename, en_QDISK_NEW_IMAGE kind ) {
#ifdef COMPILE_FOR_EMULATOR
    char *err = NULL;
    int ret = qdisk_create_image_kind_ex ( filename, kind, &err );
    if ( ret != 0 ) {
        if ( ( filename != NULL ) && ( filename[0] != 0x00 ) ) {
            baseui_error ( "Can't create the Quick Disk image '%s': %s", filename, err ? err : "unknown error" );
        };
        g_free ( err );
    };
    return ret;
}


int qdisk_create_image_kind_ex ( const char *filename, en_QDISK_NEW_IMAGE kind, char **err_text ) {
    if ( err_text ) *err_text = NULL;
#define QDISK_CREATE_FAIL( code, ... ) do { if ( err_text ) *err_text = g_strdup_printf ( __VA_ARGS__ ); return ( code ); } while ( 0 )
#else
int qdisk_create_image_kind ( const char *filename, en_QDISK_NEW_IMAGE kind ) {
#define QDISK_CREATE_FAIL( code, ... ) return ( code )
#endif


    if ( ( filename == NULL ) || ( filename[0] == 0x00 ) ) QDISK_CREATE_FAIL ( -1, "invalid file name" );
#ifdef COMPILE_FOR_EMULATOR
    {
        char *busy = qdisk_file_in_use_text ( filename );
        if ( busy ) {
            if ( err_text ) *err_text = busy;
            else g_free ( busy );
            return -2;
        };
    }
#endif

    st_QD_IMAGE img = { QD_FORMAT_UNKNOWN, NULL, 0 };
    en_QD_ERROR err;
    uint32_t pad_to = 0;

    switch ( kind ) {
        case QDISK_NEW_MZQ_BLANK:
            err = qd_mzq_new_blank ( &img, QDISK_FORMAT_SIZE );
            break;
        case QDISK_NEW_MZQ_FORMATTED:
            /* jako QF z monitoru na nenaformátovaném obrazu: formát 61 454 B
             * a za ním nuly do QDISK_FORMAT_SIZE */
            err = qd_mzq_new_formatted ( &img );
            pad_to = QDISK_FORMAT_SIZE;
            break;
        case QDISK_NEW_QDF_BLANK:
            err = qd_qdf_new_blank ( &img );
            break;
        case QDISK_NEW_QDF_FORMATTED:
            err = qd_qdf_new_formatted ( &img );
            break;
#ifdef COMPILE_FOR_EMULATOR
        case QDISK_NEW_QD_SHARP:
        case QDISK_NEW_QD_HXC:
        case QDISK_NEW_QD_FLASHFLOPPY: {
            const mz_qd_image_format_t formats[] = {
                MZ_QD_IMAGE_FORMAT_SHARP_LOGICAL, MZ_QD_IMAGE_FORMAT_HXC, MZ_QD_IMAGE_FORMAT_FLASHFLOPPY
            };
            mz_qd_image_profile_t profile;
            mz_qd_image_profile_init_default ( &profile, formats[kind - QDISK_NEW_QD_SHARP] );
            err = qd_mzq_new_formatted ( &img );
            if ( err != QD_OK ) break;
            uint8_t *encoded = NULL;
            size_t size = 0;
            mz_qd_image_error_t status = mz_qd_image_encode ( img.data, img.size, &profile, &encoded, &size );
            qd_image_free ( &img );
            if ( status != MZ_QD_IMAGE_OK )
                QDISK_CREATE_FAIL ( -1, "can't build the image: %s", mz_qd_image_error_string ( status ) );
            img.data = encoded;
            img.size = (uint32_t)size;
            break;
        }
#endif
        default:
            err = QD_ERROR_ARG;
            break;
    };
    if ( err != QD_OK ) {
        fprintf ( stderr, "%s():%d - can't build a new Quick Disk image: %s\n", __func__, __LINE__, qd_error_string ( err ) );
        qd_image_free ( &img );
        QDISK_CREATE_FAIL ( -1, "can't build the image: %s", qd_error_string ( err ) );
    };

    printf ( "\nQuick Disk: create new QD image '%s'\n", filename );

    FILE *fp;
    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( fp, filename, FS_LAYER_FMODE_W ) ) {
        DBGPRINTF ( DBGERR, "fopen()\n" );
        int e = errno;
        qd_image_free ( &img );
        QDISK_CREATE_FAIL ( -1, "can't create the file: %s", strerror ( e ) );
    };

    int ret = 0;
    unsigned len = 0;
    if ( ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( fp, img.data, img.size, &len ) ) || ( len != img.size ) ) {
        DBGPRINTF ( DBGERR, "fwrite() error\n" );
        ret = -1;
    };
    /* doplnění nulami na pad_to (MZQ naformátovaný) */
    if ( ( ret == 0 ) && ( pad_to > img.size ) ) {
        uint8_t zero [ 256 ];
        memset ( zero, 0x00, sizeof ( zero ) );
        uint32_t left = pad_to - img.size;
        while ( ( ret == 0 ) && left ) {
            uint32_t n = ( left > sizeof ( zero ) ) ? (uint32_t) sizeof ( zero ) : left;
            if ( ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( fp, zero, n, &len ) ) || ( len != n ) ) {
                DBGPRINTF ( DBGERR, "fwrite() error\n" );
                ret = -1;
            };
            left -= n;
        };
    };
    qd_image_free ( &img );

    if ( FS_LAYER_FR_OK != FS_LAYER_FSYNC ( fp ) ) {
        DBGPRINTF ( DBGERR, "fsync()\n" );
        ret = -1;
    };
    FS_LAYER_FCLOSE ( fp );

    if ( ret != 0 ) QDISK_CREATE_FAIL ( -1, "can't write the file: %s", strerror ( errno ) );
    return 0;
}
#undef QDISK_CREATE_FAIL


#ifdef COMPILE_FOR_EMULATOR
/* QF overwrites a fixed prefix even when the previous image extends beyond it.
 * Ignore that old suffix only if none of its bytes were changed by the guest. */
static int qdisk_external_kept_format_suffix ( const uint8_t *data, size_t size ) {
    const size_t boundary = QD_MZQ_FORMATTED_SIZE;
    const mz_qd_image_profile_t *profile = &g_qdisk.external_profile;
    if ( !g_qdisk.external_container || size <= boundary ||
         memcmp ( data + boundary - 3, "CRC", 3 ) != 0 ) return 0;

    uint8_t *original = NULL;
    size_t original_size = 0;
    const mz_qd_image_error_t status = mz_qd_image_decode (
        g_qdisk.external_container, profile->container_size, &original, &original_size, NULL );
    int unchanged = 0;
    if ( status == MZ_QD_IMAGE_OK && original_size > boundary ) {
        const size_t common = MIN ( original_size, size );
        unchanged = memcmp ( data + boundary, original + boundary, common - boundary ) == 0;
        const uint8_t *longer = size > original_size ? data : original;
        const size_t end = MAX ( original_size, size );
        for ( size_t i = common; unchanged && i < end; ++i ) {
            unchanged = longer[i] == 0;
        }
    }
    free ( original );
    return unchanged;
}

static mz_qd_image_error_t qdisk_encode_external ( const uint8_t *data, size_t size,
                                                  uint8_t **encoded, size_t *encoded_size ) {
    const mz_qd_image_profile_t *profile = &g_qdisk.external_profile;
    mz_qd_image_error_t error = mz_qd_image_encode ( data, size, profile, encoded, encoded_size );
    if ( error == MZ_QD_IMAGE_ERROR_UNSUPPORTED && qdisk_external_kept_format_suffix ( data, size ) ) {
        error = mz_qd_image_encode ( data, QD_MZQ_FORMATTED_SIZE, profile, encoded, encoded_size );
    }
    if ( error == MZ_QD_IMAGE_OK && profile->format != MZ_QD_IMAGE_FORMAT_SHARP_LOGICAL
         && g_qdisk.external_container ) {
        size_t start = profile->track_offset + profile->window_start;
        if ( profile->format == MZ_QD_IMAGE_FORMAT_HXC ) start -= MIN ( profile->window_start, 32u );
        const size_t end = (size_t)profile->track_offset + profile->window_end;
        memcpy ( *encoded, g_qdisk.external_container, start );
        memcpy ( *encoded + end, g_qdisk.external_container + end, *encoded_size - end );
    }
    return error;
}

int qdisk_save_image_as ( const char *path, en_QD_FORMAT format, st_QDISK_SAVE_AS_RESULT *res, char **err_text ) {
    st_QDISK_SAVE_AS_RESULT r;
    memset ( &r, 0x00, sizeof ( r ) );
    r.format = format;
    if ( err_text ) *err_text = NULL;
    int ret = QDISK_SAVE_AS_OK;
    uint8_t *data = NULL;
    uint32_t size = 0;
    st_QD_IMAGE qdf = { QD_FORMAT_UNKNOWN, NULL, 0 };
    char *msg = NULL;

    /* UNKNOWN requests a copy in the currently mounted .qd container. */
    const int native = format == QD_FORMAT_UNKNOWN && g_qdisk.external_container != NULL;
    if ( ( path == NULL ) || ( path[0] == 0x00 ) || ( !native && format != QD_FORMAT_MZQ && format != QD_FORMAT_QDF ) ) {
        ret = QDISK_SAVE_AS_ARG;
        msg = g_strdup ( "invalid file name or format" );
        goto done;
    };
    if ( ( g_qdisk.connected != QDISK_CONNECTED ) || ( g_qdisk.type != QDISK_TYPE_IMAGE ) ) {
        ret = QDISK_SAVE_AS_NO_IMAGE;
        msg = g_strdup ( "the Quick Disk drive has no image (it is not connected or works in the virtual or Unicard mode)" );
        goto done;
    };
    data = qdisk_card_medium_copy ( 0, &size, NULL );
    if ( data == NULL ) {
        ret = QDISK_SAVE_AS_NO_IMAGE;
        msg = g_strdup ( "the Quick Disk drive has no image" );
        goto done;
    };
    msg = qdisk_file_in_use_text ( path );
    if ( msg ) {
        ret = QDISK_SAVE_AS_SAME_FILE;
        goto done;
    };

    if ( native ) {
        st_HANDLER output = g_qdisk.handler;
        uint8_t *encoded = NULL;
        size_t encoded_size = g_qdisk.external_profile.container_size;
        if ( output.spec.memspec.updated ) {
            mz_qd_image_error_t status = qdisk_encode_external ( data, size, &encoded, &encoded_size );
            if ( status != MZ_QD_IMAGE_OK ) {
                ret = QDISK_SAVE_AS_CONVERT;
                msg = g_strdup ( mz_qd_image_error_string ( status ) );
                goto done;
            }
        }
        output.spec.memspec.ptr = encoded ? encoded : g_qdisk.external_container;
        output.spec.memspec.size = encoded_size;
        st_GENERIC_DRIVER_RESCUE rescue = { 0 };
        if ( generic_driver_save_memory_safe ( &output, path, NULL,
                GENERIC_DRIVER_SAVE_ATOMIC_REPLACE | GENERIC_DRIVER_SAVE_CREATE_MISSING, &rescue ) != EXIT_SUCCESS ) {
            ret = QDISK_SAVE_AS_WRITE;
            msg = g_strdup_printf ( "can't write the file: %s", g_strerror ( rescue.fail_errno ) );
            const char *recovery_path = generic_driver_rescue_path ( &rescue );
            if ( recovery_path ) {
                char *with_recovery = g_strdup_printf ( "%s (recovery copy: %s)", msg, recovery_path );
                g_free ( msg );
                msg = with_recovery;
            }
        } else r.size = (uint32_t)encoded_size;
        generic_driver_rescue_forget ( &rescue );
        free ( encoded );
        goto done;
    }
    r.from_qdf = g_qdisk.track ? 1 : 0;
    const uint8_t *out = data;
    uint32_t out_size = size;
    en_QD_FORMAT src_format = r.from_qdf ? QD_FORMAT_QDF : QD_FORMAT_MZQ;
    if ( format != src_format ) {
        /* převod MZQ -> QDF nebo stopy QDF -> MZQ (knihovna qd), se zprávou */
        st_QD_IMAGE src;
        en_QD_ERROR err = qd_image_from_buffer ( &src, src_format, data, size );
        if ( err == QD_OK ) {
            if ( format == QD_FORMAT_QDF ) {
                err = qd_qdf_from_mzq ( &src, &qdf, &r.report );
            } else {
                err = qd_qdf_to_mzq ( &src, QDISK_FORMAT_SIZE, &qdf, &r.report );
            };
            qd_image_free ( &src );
        };
        r.has_report = 1;
        r.lossy = ( qd_conv_report_lossy ( &r.report ) == 1 ) ? 1 : 0;
        if ( err != QD_OK ) {
            ret = QDISK_SAVE_AS_CONVERT;
            msg = g_strdup_printf ( "the image can't be converted to %s: %s",
                                    ( format == QD_FORMAT_QDF ) ? "QDF" : "MZQ", qd_error_string ( err ) );
            goto done;
        };
        out = qdf.data;
        out_size = qdf.size;
    };

    GError *gerr = NULL;
    if ( !g_file_set_contents ( path, (const gchar*) out, (gssize) out_size, &gerr ) ) {
        ret = QDISK_SAVE_AS_WRITE;
        msg = g_strdup_printf ( "can't write the file: %s", gerr ? gerr->message : "unknown error" );
        g_clear_error ( &gerr );
        goto done;
    };
    r.size = out_size;
    fprintf ( stderr, "qdisk: saved a copy of the Quick Disk image as %s '%s' (%u B)\n",
              ( format == QD_FORMAT_QDF ) ? "QDF" : "MZQ", path, out_size );

done:
    if ( msg ) fprintf ( stderr, "qdisk: can't save a copy of the Quick Disk image as '%s': %s\n", path ? path : "", msg );
    if ( err_text ) *err_text = msg;
    else g_free ( msg );
    qd_image_free ( &qdf );
    g_free ( data );
    if ( res ) *res = r;
    return ret;
}
#endif


void qdisk_virt_open_directory ( char *dirpath ) {


    if ( g_qdisk.connected == QDISK_CONNECTED ) {

        /* Dosavadní obraz se zavře (uloží) dřív, než se stav nastaví na
         * "bez disku": qdisk_close() pracuje jen s připraveným obrazem
         * a jinak by kopii neuložil a soubor nechal otevřený (E27 N21,
         * chyba i ve 2.0.7). */
        qdisk_close ( );
        g_qdisk.status = QDSTS_NO_DISC;

        qdisk_drive_reset ( );

        if ( strlen ( dirpath ) != 0 ) {

            unsigned read_only_flag;
            int cli_readonly = 0;
#ifdef COMPILE_FOR_EMULATOR
            /* --qd-readonly (qdisk_cli.h) chrání jen pro tento běh, INI se nemění */
            cli_readonly = qdisk_cli_readonly ( ) ? 1 : 0;
#endif
            if ( ( 0 != cfgelement_get_bool_value ( g_elm_wrprt ) ) || cli_readonly ) {
                read_only_flag = QDSTS_IMG_READONLY;
            } else {
                read_only_flag = 0;
            };

            FS_LAYER_DIR_HANDLE *dh = FS_LAYER_DIR_OPEN ( dirpath );

            if ( dh != NULL ) {
                FS_LAYER_DIR_CLOSE ( dh );
                g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | read_only_flag;
                cfgelement_set_text_value ( g_elm_virt_fp, dirpath );

            } else {
                cfgelement_set_text_value ( g_elm_virt_fp, "" );
#ifdef COMPILE_FOR_EMULATOR
                baseui_error ( "Can't open dir '%s': %s", dirpath, FS_LAYER_GET_ERROR_MESSAGE ( ) );
#endif
            };
        } else {
#ifdef COMPILE_FOR_EMULATOR
            cfgelement_set_text_value ( g_elm_virt_fp, "" );
#endif
        };

    } else {
        g_qdisk.status = QDSTS_NO_DISC;
    };
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Největší přípustná velikost souboru QDF v bajtech.
 *
 * Soubor QDF nese jednu stranu disku tak, jak ji přečetla mechanika: bajty
 * bloků i mezery mezi nimi. Známé obrazy mají 16 + 81 920 B (výjimečně
 * o pár set bajtů víc), stejného řádu jako stopa emulace (QDISK_FORMAT_SIZE,
 * 82 958 B). Násobek 4 dává rezervu pro záznam s delšími mezerami (jiná
 * rychlost čtení při pořízení obrazu, `[neověřeno]` - takový obraz neznáme)
 * a přitom drží načtení celého souboru do paměti pod 0,5 MB. Delší soubor
 * není jedna strana Quick Disku a odmítne se bez načtení.
 */
#define QDISK_QDF_MAX_FILE_SIZE ( QD_QDF_HEADER_SIZE + 4u * QDISK_FORMAT_SIZE )


/**
 * @brief Pozná soubor QDF podle hlavičky a ověří, že ho jde vložit jako stopu.
 *
 * Přečte prvních QD_QDF_HEADER_SIZE bajtů souboru; nezačínají-li textem
 * `-QD format-` (qd_detect_format()), vrátí 0. Jinak zkontroluje velikost:
 * nejvýš QDISK_QDF_MAX_FILE_SIZE (větší soubor není jedna strana Quick
 * Disku) a víc než samotná hlavička (stopa musí mít aspoň bajt). Obsah
 * stopy se nekontroluje: vložit jde i prázdnou stopu (disk k naformátování)
 * a stopu s vadnými bloky (chyby hlásí emulace SIO podle CRC ve stopě).
 *
 * @param filepath Cesta k souboru v UTF-8.
 * @param out_reason Výstup: při návratu -1 statický anglický text důvodu
 *                   (pro hlášení uživateli), jinak NULL.
 * @return 1 = soubor QDF přípustné velikosti, 0 = soubor není QDF (nebo nejde
 *         otevřít - chybu pak ohlásí běžné otevření obrazu), -1 = hlavička QDF,
 *         ale soubor je příliš velký nebo bez stopy.
 * @note Volat z vlákna, které vkládá médium (UI/lifecycle, ne horká cesta).
 */
static int qdisk_qdf_probe ( const char *filepath, const char **out_reason ) {
    *out_reason = NULL;

    FILE *fp = NULL;
    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( fp, filepath, FS_LAYER_FMODE_RO ) ) return 0;
    uint8_t head[QD_QDF_HEADER_SIZE];
    size_t got = fread ( head, 1, sizeof ( head ), fp );
    if ( ( got < QD_QDF_SIGNATURE_SIZE ) || ( QD_FORMAT_QDF != qd_detect_format ( head, (uint32_t) got ) ) ) {
        fclose ( fp );
        return 0;
    };
    /* ftell() vrací long, soubor nad 2 GB (nebo chyba) dá -1 a odmítne se také */
    long fsize = -1;
    if ( 0 == fseek ( fp, 0, SEEK_END ) ) fsize = ftell ( fp );
    fclose ( fp );
    if ( ( fsize < 0 ) || ( (unsigned long) fsize > QDISK_QDF_MAX_FILE_SIZE ) ) {
        fprintf ( stderr, "qdisk: QDF image '%s' is too large (%ld B, at most %lu B)\n",
                  filepath, fsize, (unsigned long) QDISK_QDF_MAX_FILE_SIZE );
        *out_reason = "the file is too large for a Quick Disk image";
        return -1;
    };
    if ( (unsigned long) fsize <= QD_QDF_HEADER_SIZE ) {
        fprintf ( stderr, "qdisk: QDF image '%s' has no track (%ld B)\n", filepath, fsize );
        *out_reason = "the file has no track after the QDF header";
        return -1;
    };
    return 1;
}


/**
 * @brief Vrátí stav ochrany a režim uložení do stavu bez vloženého obrazu.
 *
 * Stejné hodnoty jako qdisk_close() po zavření obrazu: user_readonly,
 * fs_readonly a readonly 0, storage_mode CACHED (výchozí; při dalším vložení
 * se ochrana i režim spočtou znovu z nastavení). Volá se v chybových
 * větvích vložení, aby okno a MCP neukazovaly ochranu nebo režim obrazu,
 * který se nevložil.
 *
 * @post g_qdisk.user_readonly == g_qdisk.fs_readonly == g_qdisk.shared_readonly == g_qdisk.replay_protect == g_qdisk.readonly == 0,
 *       g_qdisk.storage_mode == QDISK_STORAGE_CACHED.
 */
static void qdisk_mount_state_clear ( void ) {
    g_qdisk.user_readonly = 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.shared_readonly = 0;
    g_qdisk.replay_protect = 0;
    g_qdisk.readonly = 0;
    g_qdisk.storage_mode = QDISK_STORAGE_CACHED;
}


static int qdisk_path_is_external ( const char *path ) {
    size_t len = strlen ( path );
    return len >= 3 && g_ascii_strcasecmp ( path + len - 3, ".qd" ) == 0;
}


/* Bound the input before reading it; all supported .qd profiles hold one track. */
static mz_qd_image_error_t qdisk_read_external ( const char *path, gchar **container, gsize *container_size,
                                                uint8_t **logical, size_t *logical_size, mz_qd_image_profile_t *profile ) {
    GStatBuf st;
    if ( g_stat ( path, &st ) != 0 || !S_ISREG ( st.st_mode ) )
        return MZ_QD_IMAGE_ERROR_FORMAT;
    if ( st.st_size > 1024 * 1024 )
        return MZ_QD_IMAGE_ERROR_UNSUPPORTED;
    if ( !g_file_get_contents ( path, container, container_size, NULL ) )
        return MZ_QD_IMAGE_ERROR_FORMAT;
    if ( *container_size > 1024 * 1024 )
        return MZ_QD_IMAGE_ERROR_UNSUPPORTED;
    mz_qd_image_error_t result = mz_qd_image_decode_with_profile (
        (const uint8_t *)*container, *container_size, logical, logical_size, profile );
    if ( result == MZ_QD_IMAGE_OK && *logical_size > QDISK_IMAGE_MAX_SIZE )
        return MZ_QD_IMAGE_ERROR_CAPACITY;
    return result;
}


/**
 * @brief Interní mount IMAGE / UNICARD souboru s volitelným override storage
 *        mode a user_readonly.
 *
 * Sdílená implementace pro veřejné `qdisk_open_image()` (defaults z CFGELM) a
 * pro Fázi 5 UNICARD lock (force CACHED + RO bez zápisu do INI).
 *
 * Override parametry umožňují vynutit runtime hodnoty (RO / storage mode) bez
 * toho aby se sahalo do CFGELM - user pref tak zůstane neporušený. Po unmount
 * UNICARD modu nás čeká reopen jako IMAGE, kde se hodnoty zase načtou z INI.
 *
 * @param filepath Cesta k souboru .mzq, .qdf nebo .qd. Prázdný string = vyčistit CFGELM
 *                 `mz1f11_std_filepath` a skončit. Obraz QDF (pozná se podle
 *                 hlavičky, ne podle přípony) se vloží jako stopa
 *                 (qd_track_setup()) ve stejném režimu uložení a se stejnou
 *                 ochranou jako MZQ; příliš velký soubor nebo soubor bez
 *                 stopy se odmítne (qdisk_qdf_probe()). Při chybě výměny
 *                 zůstává dosavadní obraz v mechanice.
 * @param mode_override `(en_QDISK_STORAGE_MODE)` hodnota = force, `-1` =
 *                 default (parse `g_elm_storage_mode` z INI).
 * @param force_user_readonly `0` nebo `1` = force, `-1` = default (čti z
 *                 `g_elm_wrprt`). CLI `--qd-readonly` (qdisk_cli_readonly())
 *                 ochranu zapne vždy, i přes force 0.
 * @param suppress_cfg_write `1` = neměnit `g_elm_std_fp` (CFGELM user pref).
 *                 Pro UNICARD branch, kde se mountuje Unicard loader image z
 *                 jiné cesty než kterou má user nastavenou v INI; user pref
 *                 (`mz1f11_std_filepath`) musí zůstat netknutý, aby ho byl k
 *                 dispozici po deactivate. `0` = standardní chování (zapíše
 *                 cestu do CFGELM).
 *
 * @note Volat z UI/lifecycle threadu (ne z hot path - sahá na FS).
 * @note Naplní `g_qdisk.filename`, `g_qdisk.storage_mode`, `g_qdisk.user_readonly`,
 *       `g_qdisk.fs_readonly`, `g_qdisk.readonly`, `g_qdisk.handler*`,
 *       `g_qdisk.file_backed`, `g_qdisk.fileid` a `g_qdisk.status`.
 */
static int qdisk_open_image_internal ( const char *filepath,
                                        int mode_override,
                                        int force_user_readonly,
                                        int suppress_cfg_write ) {
    if ( g_qdisk.connected != QDISK_CONNECTED ) {
        g_qdisk.status = QDSTS_NO_DISC;
        return filepath[0] ? -1 : 0;
    }
    if ( !filepath[0] ) {
        qdisk_close ( );
        g_qdisk.status = QDSTS_NO_DISC;
        qdisk_drive_reset ( );
        if ( !suppress_cfg_write ) cfgelement_set_text_value ( g_elm_std_fp, "" );
        return 0;
    }
    if ( strlen ( filepath ) >= sizeof ( g_qdisk.filename ) ) {
        baseui_error ( "The file path is too long:\n%s", filepath );
        return -1;
    }

    const char *qdf_reason = NULL;
    const int qdf = qdisk_qdf_probe ( filepath, &qdf_reason );
    if ( qdf < 0 ) {
        baseui_error ( "Can't read QDF image '%s': %s", filepath, qdf_reason );
        goto failed;
    }

    /* A cached remount of the same file must read the just-saved content. */
    if ( g_qdisk.handler_valid && !qdisk_save_before_release ( ) ) return -1;

    const int external = qdf == 0 && qdisk_path_is_external ( filepath );
    gchar *container = NULL;
    gsize container_size = 0;
    uint8_t *logical = NULL;
    size_t logical_size = 0;
    mz_qd_image_profile_t profile = { 0 };
    const int fs_readonly = QDISK_ACCESS ( filepath, W_OK ) == -1;
    int external_readonly = 0;
    if ( external ) {
        mz_qd_image_error_t status = qdisk_read_external ( filepath, &container, &container_size,
                                                          &logical, &logical_size, &profile );
        if ( status != MZ_QD_IMAGE_OK ) {
            baseui_error ( "Can't read QD image '%s': %s", filepath, mz_qd_image_error_string ( status ) );
            g_free ( container );
            free ( logical );
            goto failed;
        }
        external_readonly = !mz_qd_image_can_rewrite ( (const uint8_t *)container, container_size,
                                                 logical, logical_size, &profile );
    }

    int user_readonly = force_user_readonly >= 0 ? force_user_readonly != 0 : cfgelement_get_bool_value ( g_elm_wrprt );
    user_readonly |= qdisk_cli_readonly ( ) != 0;
    en_QDISK_STORAGE_MODE mode = mode_override >= 0 ? (en_QDISK_STORAGE_MODE)mode_override :
                                 qdisk_parse_storage_mode ( cfgelement_get_text_value ( g_elm_storage_mode ) );
    if ( external && mode == QDISK_STORAGE_DIRECT ) mode = QDISK_STORAGE_CACHED;

    st_FDC_FILEID id = { 0 };
    fdc_fileid_init ( &id, filepath );
    const char *writer = mediafile_writer_find ( &id, MEDIAFILE_SUBSYS_QDISK );
    if ( !writer && s_qdisk_aux.handler_valid && s_qdisk_aux.storage_mode != QDISK_STORAGE_DISCARD
         && fdc_fileid_same ( &s_qdisk_aux.fileid, &id ) ) {
        writer = "the second Quick Disk drive of the card";
    }
    const int readonly = user_readonly || fs_readonly || external_readonly || writer;

    /* Keep the old handler and disk state until the replacement is ready. */
    st_HANDLER next = { 0 };
    st_DRIVER *driver = &g_memory_driver_static;
    st_HANDLER *h;
    if ( external ) {
        h = generic_driver_open_memory ( &next, driver, MAX ( (uint32_t)logical_size, QDISK_FORMAT_SIZE ) );
        if ( h && h->spec.memspec.ptr ) memcpy ( h->spec.memspec.ptr, logical, logical_size );
    } else if ( mode == QDISK_STORAGE_DIRECT ) {
        driver = &g_file_driver;
        h = generic_driver_open_file ( &next, driver, (char *)filepath,
                                      readonly ? FILE_DRIVER_OPMODE_RO : FILE_DRIVER_OPMODE_RW );
    } else {
        h = generic_driver_open_memory_from_file ( &next, driver, filepath );
    }
    free ( logical );

    if ( !h || driver->err != GENERIC_DRIVER_ERROR_NONE || next.err != HANDLER_ERROR_NONE ) {
        baseui_error ( "Can't open file '%s': %s", filepath, generic_driver_error_message ( &next, driver ) );
        if ( next.status & HANDLER_STATUS_READY ) generic_driver_close ( &next );
        fdc_fileid_clear ( &id );
        g_free ( container );
        goto failed;
    }

    if ( writer ) {
        fprintf ( stderr, "Quick Disk: image '%s' is written by %s; it is inserted write-protected\n",
                  filepath, writer );
    }
    /* The old image was saved above, or the user explicitly discarded its changes. */
    qdisk_close_internal ( 0 );
    qdisk_drive_reset ( );
    qdisk_image_origin_clear ( );
    g_strlcpy ( g_qdisk.filename, filepath, sizeof ( g_qdisk.filename ) );
    g_qdisk.handler = next;
    if ( next.type == HANDLER_TYPE_FILE ) g_qdisk.handler.spec.filespec.filename = g_qdisk.filename;
    g_qdisk.handler_valid = 1;
    g_qdisk.file_backed = 1;
    g_qdisk.fileid = id;
    g_qdisk.storage_mode = mode;
    g_qdisk.user_readonly = user_readonly;
    g_qdisk.fs_readonly = fs_readonly;
    g_qdisk.external_readonly = external_readonly;
    g_qdisk.shared_readonly = writer != NULL;
    g_qdisk.readonly = readonly;
    if ( external ) {
        g_qdisk.external_profile = profile;
        g_qdisk.external_container = (uint8_t *)container;
        fdc_fileprint_data ( &g_qdisk.fileprint, container, container_size );
        container = NULL;
    } else if ( next.type == HANDLER_TYPE_MEMORY ) {
        fdc_fileprint_data ( &g_qdisk.fileprint, next.spec.memspec.ptr, next.spec.memspec.size );
    }
    g_free ( container );
    qd_track_setup ( &g_qdisk );
    if ( g_qdisk.track ) {
        fprintf ( stderr, "qdisk: QDF image '%s' inserted as a track of %u B\n", filepath, g_qdisk.track_len );
    }
    generic_driver_set_handler_readonly_status ( &g_qdisk.handler, readonly );
    g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | ( readonly ? QDSTS_IMG_READONLY : 0 );
    qd_note_medium_change ( );
    if ( !suppress_cfg_write ) cfgelement_set_text_value ( g_elm_std_fp, (char *)filepath );
    return 0;

failed:
    if ( !g_qdisk.handler_valid ) {
        g_qdisk.filename[0] = 0;
        qdisk_mount_state_clear ( );
        if ( !suppress_cfg_write ) cfgelement_set_text_value ( g_elm_std_fp, "" );
    }
    return -1;
}


/**
 * @brief Mount QD image z RAM bufferu (žádný file backing).
 *
 * Slouží jako alternativa k `qdisk_open_image_internal` pro situace, kdy
 * zdrojem QD image není soubor na disku, ale data drížená v paměti
 * emulátoru. Aktuálně se používá pro uc3 SDERR fallback: pokud při
 * UNICARD QD mountu chybí `{SD}/unicard/mzfloader.mzq`, vyrobíme MZQ
 * z embedded SDERR MZF a namountujeme ho odsud.
 *
 * Médium karty Unicard bez souboru (qdisk_card_open_buffer()) se vkládá
 * zapisovatelné v režimu DISCARD.
 *
 * Vlastnosti mountu (žádné CFGELM lookup):
 *   - storage_mode = @p mode (CACHED u zavaděče, DISCARD u média karty;
 *     zápisy končí v RAM kopii, do souboru se nikdy nesynchronizují, protože
 *     `file_backed` = 0)
 *   - user_readonly = readonly = @p readonly, fs_readonly = 0
 *   - suppress_cfg_write = vždy: nemodifikujeme `g_elm_std_fp` (user
 *     pref pro IMAGE mode musí zůstat netknutý)
 *   - `g_qdisk.filename` se naplní `virtual_filename` (= informativní
 *     pseudo-cesta pro diagnostiku, není to skutečný soubor)
 *   - `file_backed` = 0 a `replay_image` = 0: obraz se do souboru nezapíše
 *     nikdy a načtení snapshotu ho nechává jako vložené médium
 *
 * @param data              ukazatel na MZQ data v paměti
 * @param size              velikost MZQ (= 92 + body_size)
 * @param virtual_filename  pseudo-cesta zapsaná do `g_qdisk.filename`
 *                          (např. `"[unicard:sderr-fallback.mzq]"`); ne NULL
 * @param readonly          1 = chráněné proti zápisu (QDSTS_IMG_READONLY)
 * @param mode              režim úložiště (CACHED nebo DISCARD, ne DIRECT)
 *
 * @note Volat z UI/lifecycle threadu (ne z hot path).
 * @note Pokud `g_qdisk.connected != QDISK_CONNECTED`, nastaví jen
 *       `g_qdisk.status = QDSTS_NO_DISC` a skončí.
 */
static void qdisk_open_image_from_buffer_internal ( const uint8_t *data,
                                                    uint32_t size,
                                                    const char *virtual_filename,
                                                    int readonly,
                                                    en_QDISK_STORAGE_MODE mode ) {

    if ( g_qdisk.connected != QDISK_CONNECTED ) {
        g_qdisk.status = QDSTS_NO_DISC;
        return;
    };

    /* Dosavadní obraz se zavře (uloží) dřív, než se stav nastaví na
     * "bez disku": qdisk_close() pracuje jen s připraveným obrazem
     * a jinak by kopii neuložil a soubor nechal otevřený (E27 N21,
     * chyba i ve 2.0.7). */
    qdisk_close ( );
    g_qdisk.status = QDSTS_NO_DISC;

    qdisk_drive_reset ( );

    if ( ( data == NULL ) || ( size == 0 ) ) return;

    /* 3-state R/O: memory image nemá file backing, fs_readonly = 0;
     * volající si R/O vynucuje přes user_readonly (= CFGELM-bypass). */
    g_qdisk.user_readonly = readonly ? 1 : 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.readonly = g_qdisk.user_readonly;
    unsigned read_only_flag = readonly ? QDSTS_IMG_READONLY : 0;

    /* Pseudo-cesta jen pro diagnostiku - není to skutečný soubor. */
    size_t maxlen = sizeof ( g_qdisk.filename ) - 1;
    strncpy ( g_qdisk.filename, virtual_filename, maxlen );
    g_qdisk.filename[maxlen] = 0x00;

    /* Vždy memory_driver - DIRECT (= file backing) by neměl smysl, žádný
     * soubor neexistuje. */
    g_qdisk.storage_mode = ( mode == QDISK_STORAGE_DISCARD ) ? QDISK_STORAGE_DISCARD : QDISK_STORAGE_CACHED;

    st_DRIVER *driver = &g_memory_driver_static;
    st_HANDLER *h = generic_driver_open_memory ( &g_qdisk.handler, driver, size );

    if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( g_qdisk.handler.err != HANDLER_ERROR_NONE ) ) {
        fprintf ( stderr, "%s(%d): failed to open in-memory QD image '%s' (%u B): %s\n",
                  __FILE__, __LINE__, virtual_filename, size,
                  generic_driver_error_message ( &g_qdisk.handler, driver ) );
        baseui_error ( "Can't open in-memory image '%s': %s", virtual_filename,
                       generic_driver_error_message ( &g_qdisk.handler, driver ) );
        g_qdisk.filename[0] = 0x00;
        return;
    };

    /* Naplníme alokovaný memory buffer dodanými daty. memspec.ptr platí
     * po úspěšném open_memory (= viz generic_driver_open_memory v
     * libs/generic_driver/generic_driver.c). */
    memcpy ( g_qdisk.handler.spec.memspec.ptr, data, size );

    g_qdisk.handler_valid = 1;
    qdisk_image_origin_clear ( ); /* obraz z paměti: žádný soubor, ne přehrání vstupů */
    qd_track_setup ( &g_qdisk );  /* QDF i z paměti jako stopa */
    generic_driver_set_handler_readonly_status ( &g_qdisk.handler, g_qdisk.readonly );
    g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | read_only_flag;
    /* nové vložení z paměti: dřívější souhlas se zahozením neplatí */
    qd_note_medium_change ( );
}
#endif /* COMPILE_FOR_EMULATOR */


void qdisk_open_image ( char *filepath ) {
#ifdef COMPILE_FOR_EMULATOR
    /* Veřejné API - defaultní mount, hodnoty z CFGELM. UNICARD lock branch
     * (Faze 5) volá qdisk_open_image_internal() s explicitními override
     * hodnotami, ne přes tuto funkci. */
    qdisk_open_image_internal ( filepath, -1, -1, 0 );
#else
    /* Unicard FW build - generic_driver neni dostupny, ponecháváme původní
     * FS_LAYER cestu beze změny (3-state R/O pole neexistují, storage mode
     * není zaveden). */
    if ( g_qdisk.connected == QDISK_CONNECTED ) {

        g_qdisk.status = QDSTS_NO_DISC;

        qdisk_drive_reset ( );
        qdisk_close ( );

        if ( strlen ( filepath ) != 0 ) {

            unsigned read_only_flag;
            int readonly_effective;

            if ( ( 0 != cfgelement_get_bool_value ( g_elm_wrprt ) ) || ( baseui_tools_file_access ( filepath, W_OK ) == -1 ) ) {
                read_only_flag = QDSTS_IMG_READONLY;
                readonly_effective = 1;
            } else {
                read_only_flag = 0;
                readonly_effective = 0;
            };

            char *open_file_mode = readonly_effective ? FS_LAYER_FMODE_RO : FS_LAYER_FMODE_RW;
            if ( FS_LAYER_FR_OK == FS_LAYER_FOPEN ( g_qdisk.image_fp, filepath, open_file_mode ) ) {
                g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | read_only_flag;
            };
        };

    } else {
        g_qdisk.status = QDSTS_NO_DISC;
    };
#endif
}


void qdisk_open ( void ) {
    char *filepath;
    if ( g_qdisk.type == QDISK_TYPE_IMAGE ) {
        filepath = cfgelement_get_text_value ( g_elm_std_fp );
        qdisk_open_image ( filepath );
#ifdef COMPILE_FOR_EMULATOR
        filepath = cfgelement_get_text_value ( g_elm_std_fp );
        ui_qdisk_set_std_path ( filepath );
    } else if ( g_qdisk.type == QDISK_TYPE_UNICARD ) {
        const char *card_qd = unicard_card_qd_path ( );
        if ( UNICARD_TEST_IS_CONNECTED && card_qd ) {
            /* Karta má vlastní obraz Quick Disku (unicard_host_qd_attach();
             * `qd.cfg` uc3 0.26 na MZ-700 a uc3 0.37): obraz karty místo
             * zavaděče. Karta ho zapisuje přímo (DIRECT), s Read-only SD
             * (unicard_card_qd_discard()) kopie v paměti bez zápisu zpět
             * (DISCARD); ochrana jen podle souboru (volba ochrany MZ-1F11 v INI
             * se ho netýká), cesta se do INI nezapíše. Zavaděč `mzfloader.mzq`
             * mají od E18 všechny firmwary (u 0.37 i se zavaděčem SROM). */
            qdisk_open_image_internal ( card_qd, unicard_card_qd_discard ( ) ? QDISK_STORAGE_DISCARD : QDISK_STORAGE_DIRECT, 0, 1 );
        } else if ( UNICARD_TEST_IS_CONNECTED ) {
            filepath = unicard_get_mzfloader_image_filepath ( );

            /* Náhradní zavaděč firmwaru (uc3 0.26 SDERR, uc3 0.37 SROM_code,
             * E18): pokud {SD}/unicard/mzfloader.mzq neexistuje, sestavíme
             * MZQ image v RAM a namountujeme ho jako CACHED + R/O. Velikost
             * bufferu = 92 (MZQ wrapper) + 64 KB (max MZF body),
             * SDERR-800/1500 jsou ~1 KB takže to s rezervou pokryje.
             * Pro uc1 nebo když fallback není aplikovatelný vrací
             * unicard_build_fallback_mzq 0 a padá se na klasickou
             * file mount cestu (kde existující chyba zůstává). */
            uint8_t fallback_buff[ 92 + 0x10000 ];
            uint32_t fallback_size = 0;
            if ( !g_file_test ( filepath, G_FILE_TEST_IS_REGULAR ) ) {
                fallback_size = unicard_build_fallback_mzq ( fallback_buff,
                                                             sizeof ( fallback_buff ) );
            };

            if ( fallback_size > 0 ) {
                fprintf ( stderr,
                          "WARNING: Unicard QD bootstrap: '%s' not found, "
                          "mounting the firmware's embedded fallback loader image (R/O, in-memory, %u B)\n",
                          filepath, fallback_size );
                qdisk_open_image_from_buffer_internal ( fallback_buff,
                                                        fallback_size,
                                                        "[unicard:sderr-fallback.mzq]",
                                                        1, QDISK_STORAGE_CACHED );
            } else {
                /* Faze 5 (qdisk-rewrite): UNICARD lock.
                 * Vynutíme R/O + CACHED storage mode bez ohledu na hodnoty v INI:
                 *   - Unicard loader image spravuje Unicard FW, není určen k zápisu
                 *     z emulovaného systému (mz1f11_write_protected musí zůstat
                 *     intaktní = user pref pro IMAGE mode se nepřepisuje).
                 *   - storage_mode = CACHED znamená, že případné writes končí jen
                 *     v RAM (= žádný flush do souboru loaderu); v kombinaci s
                 *     readonly=1 navíc generic_driver writes rovnou zamítne.
                 * suppress_cfg_write=1: cesta k Unicard loader image se nesmí
                 * propisovat do mz1f11_std_filepath (= user image pref). */
                qdisk_open_image_internal ( filepath,
                                            QDISK_STORAGE_CACHED,
                                            1 /* force user_readonly */,
                                            1 /* suppress CFGELM write */ );
            };
            baseui_tools_mem_free ( filepath );
        };
#endif
    } else {
        /* TODO: */
        filepath = cfgelement_get_text_value ( g_elm_virt_fp );
        qdisk_virt_open_directory ( filepath );
#ifdef COMPILE_FOR_EMULATOR
        filepath = cfgelement_get_text_value ( g_elm_virt_fp );
        ui_qdisk_set_virt_path ( filepath );
#endif
    };
    g_qdisk.virt_saved_filename[0] = 0x00;
}


/**
 * @brief Zjistí, zda jméno souboru končí příponou .qdf (bez ohledu na velikost písmen).
 *
 * @param path Cesta v UTF-8 (nesmí být NULL).
 * @return 1 = přípona .qdf, jinak 0.
 */
static int qdisk_path_is_qdf_name ( const char *path ) {
    size_t len = strlen ( path );
    return ( ( len >= 4 ) && ( 0 == g_ascii_strcasecmp ( path + len - 4, ".qdf" ) ) ) ? 1 : 0;
}


int qdisk_mount_path ( const char *path, int is_dir ) {
    if ( path == NULL || path[0] == 0 ) return -1;
    char *pathdup = g_strdup ( path );
    int rc = 0;

    if ( !is_dir && ( g_qdisk.type == QDISK_TYPE_IMAGE ) ) {
        if ( strlen ( pathdup ) >= sizeof ( g_qdisk.filename ) ) {
            baseui_error ( "The file path is too long:\n%s", pathdup );
            rc = -1;
        } else if ( QDISK_ACCESS ( pathdup, F_OK ) == -1 ) {
            en_QDISK_NEW_IMAGE kind = QDISK_NEW_MZQ_BLANK;
            if ( qdisk_path_is_external ( pathdup ) ) kind = QDISK_NEW_QD_FLASHFLOPPY;
            else if ( qdisk_path_is_qdf_name ( pathdup ) ) kind = QDISK_NEW_QDF_BLANK;
            rc = qdisk_create_image_kind ( pathdup, kind );
        }
        if ( rc == 0 ) {
            rc = qdisk_open_image_internal ( pathdup, -1, -1, 0 );
            ui_qdisk_set_std_path ( g_qdisk.filename );
        }
    } else if ( is_dir && ( g_qdisk.type == QDISK_TYPE_VIRTUAL ) ) {
        qdisk_virt_open_directory ( pathdup );
        ui_qdisk_set_virt_path ( cfgelement_get_text_value ( g_elm_virt_fp ) );
    } else {
        /* Typ mechaniky se mezi výběrem v dialogu a provedením změnil. */
        rc = -1;
    };

    /* Jediné místo, kde vložení Quick Disku z cesty uspěje (menu, overlay
     * menu, MCP): zápis do historie naposledy vložených médií. Médium je
     * vložené, když je po otevření připravené. */
    if ( ( rc == 0 ) && ( g_qdisk.status & QDSTS_IMG_READY ) ) {
        recent_media_add ( RECENT_MEDIA_QD, pathdup );
    };

    g_free ( pathdup );
    return rc;
}


#ifdef COMPILE_FOR_EMULATOR
int qdisk_mount_image_keep_cfg ( const char *path, int readonly, int *switched ) {
    if ( switched ) *switched = 0;
    if ( path == NULL || path[0] == 0 ) return -1;
    char *pathdup = g_strdup ( path );
    if ( !QDISK_TEST_CONNECTED || !QDISK_TEST_TYPE_IMAGE ) {
        /* Přepnutí na MZ-1F11 stejnými kroky jako volba v menu
         * (qdisk_switch_to_mz1f11_no_open(), sdílí ji
         * qdisk_apply_connection(QDISK_REQ_MZ1F11)), jen bez závěrečného
         * qdisk_open(): obraz z nastavení se neotevírá, hned by ho nahradil
         * dočasný obraz níže. Kdyby soubor z nastavení chyběl, qdisk_open()
         * by jeho cestu v CFGELM smazal a ohlásil chybu (tak to bylo dřív);
         * takto cesta zůstane vždy. */
        qdisk_switch_to_mz1f11_no_open ( );
        if ( switched ) *switched = 1;
    };
    /* Jako qdisk_open_image(), ale s override ochrany a bez zápisu do
     * CFGELM: mz1f11_std_filepath ani mz1f11_write_protected se nemění
     * (stejná cesta jako zavaděč Unicard, qdisk_open()). Do historie
     * médií se dočasný soubor nezapisuje. Menu ukáže vložený obraz. */
    const int external = qdisk_path_is_external ( pathdup );
    const int rc = qdisk_open_image_internal ( pathdup, -1, readonly ? 1 : 0, 1 );
    ui_qdisk_set_std_path ( g_qdisk.filename );
    g_free ( pathdup );
    return external ? rc : 0;
}
#endif


/**
 * @brief Callback file chooseru mountu (image nebo adresář virtuálního QD).
 *
 * Běží v UI vlákně (file chooser při renderu), proto mount jen zařadí
 * (qdisk_request_mount()); qdisk_mount_path() provede emu vlákno.
 *
 * @param fch Dialog (zničí se zde).
 */
static void qdisk_ui_mount_cb(baseui_fchooser_t *fch)
{
    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
        return;
    };

    if (fch->state != BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        baseui_filechooser_destroy(fch);
        return;
    };

    if ( g_qdisk.type == QDISK_TYPE_IMAGE ) {
        if ( fch->selected_filePathName ) qdisk_request_mount ( fch->selected_filePathName, 0 );
    } else {
        /* virtual QDISK */
        if ( fch->selected_path ) qdisk_request_mount ( fch->selected_path, 1 );
    };

    baseui_filechooser_destroy(fch);
}


void qdisk_ui_mount ( void ) {

    baseui_fchooser_t *fch = NULL;

    if ( g_qdisk.type == QDISK_TYPE_IMAGE ) {
        /* Filtr (syntaxe ImGuiFileDialog "popis{.přípona,...}"): obrazy MZQ
         * i QDF (QDF jako stopa, od E4b i zapisovatelný), pak jednotlivé
         * přípony. Nové jméno .qdf vytvoří prázdný QDF (qdisk_mount_path()). */
        const char *title = ( g_qdisk.status & QDSTS_IMG_READY ) ? _("Re-Mount...") : _("Mount Image...");
        fch = baseui_filechooser_open_rw_file(BASEUI_FCHOOSER_CAT_QDISK, title,
                                              "Quick Disk (*.mzq *.qdf *.qd){.mzq,.qdf,.qd}, .mzq, .qdf, .qd", NULL, NULL, cfgelement_get_text_value ( g_elm_std_fp ), qdisk_ui_mount_cb, NULL);
    } else {
        fch = baseui_filechooser_open_dir(BASEUI_FCHOOSER_CAT_QDISK, _("Select directory to mount as virtual Quick Disk"), NULL, NULL, cfgelement_get_text_value ( g_elm_virt_fp ), qdisk_ui_mount_cb, NULL);
    };

    if (!fch)
    {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    };

}


/**
 * @brief Vysune médium Quick Disku jako volba Unmount v menu.
 *
 * Zavře otevřený obraz nebo adresář a u MZ-1F11 (typ IMAGE) smaže cestu
 * obrazu v nastavení (`mz1f11_std_filepath`), u virtuálního QD cestu
 * adresáře (`mz1f11_virtual_filepath`); příští start pak mechaniku nechá
 * prázdnou. Mechanika na zavaděči Unicard (typ UNICARD) jen zavře obraz
 * zavaděče: cesta MZ-1F11 v nastavení patří obrazu, který se vloží po
 * přepnutí na MZ-1F11, a nemění se (jako při přepnutí, viz
 * qdisk_deactivate_unicard_boot_loader()). Dřív (i 2.0.7) vysunutí
 * zavaděče, např. MCP `media_eject` slot `qd`, tuto cestu smazalo.
 *
 * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
 * @post Mechanika bez obrazu (status bez QDSTS_IMG_READY); typ UNICARD:
 *       nastavení i cesta v menu beze změny.
 */
void qdisk_umount ( void ) {
    qdisk_close ( );
    if ( g_qdisk.type == QDISK_TYPE_UNICARD ) {
        /* zavaděč Unicard: cesta MZ-1F11 zůstane (obraz po přepnutí) */
    } else if ( g_qdisk.type == QDISK_TYPE_IMAGE ) {
        cfgelement_set_text_value ( g_elm_std_fp, "" );
        ui_qdisk_set_std_path ( "" );
    } else {
        cfgelement_set_text_value ( g_elm_virt_fp, "" );
        ui_qdisk_set_virt_path ( "" );
    };
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Je hlavní mechanika chráněná vlastním důvodem, tedy bez ohledu na ochranu po přehrání?
 *
 * Podle tohoto stavu se vede evidence zapisovatelů: ochrana po přehrání
 * (`replay_protect`) je dočasná, po jejím zrušení mechanika zapisuje dál,
 * takže soubor musí držet jako zapisovatel celou dobu.
 * @return 1 = volba uživatele, soubor jen pro čtení nebo sdílení, jinak 0.
 */
static int qdisk_own_readonly ( void ) {
    return ( g_qdisk.user_readonly || g_qdisk.fs_readonly || g_qdisk.external_readonly || g_qdisk.shared_readonly ) ? 1 : 0;
}


/**
 * @brief Promítne pole `readonly` do bitu stavu a do handleru.
 * @pre `readonly` je spočtené.
 */
static void qdisk_apply_readonly ( void ) {
    if ( g_qdisk.readonly ) {
        g_qdisk.status |= QDSTS_IMG_READONLY;
    } else {
        g_qdisk.status &= ~QDSTS_IMG_READONLY;
    };
    if ( g_qdisk.handler_valid ) {
        generic_driver_set_handler_readonly_status ( &g_qdisk.handler, g_qdisk.readonly );
    };
}


int qdisk_replay_protected ( void ) {
    return g_qdisk.replay_protect ? 1 : 0;
}


void qdisk_set_replay_protect ( int on ) {
    if ( ( g_qdisk.replay_protect ? 1 : 0 ) == ( on ? 1 : 0 ) ) return;
    const int virt = ( g_qdisk.type == QDISK_TYPE_VIRTUAL ) ? 1 : 0;
    if ( on ) {
        if ( !( g_qdisk.status & QDSTS_IMG_READY ) || ( !virt && !g_qdisk.file_backed ) ) return;
        /* Chráněná mechanika kopii neukládá: co čeká, uložit předem. Neúspěch
         * ochraně nebrání, změny zůstanou v kopii a uloží se po jejím zrušení. */
        if ( !virt ) ( void ) qdisk_sync_drive ( );
    };
    g_qdisk.replay_protect = on ? 1 : 0;
    /* virtuální Quick Disk vlastní pole ochrany nevede, platí volba z INI */
    const int own = virt ? ( cfgelement_get_bool_value ( g_elm_wrprt ) || qdisk_cli_readonly ( ) ) : qdisk_own_readonly ( );
    g_qdisk.readonly = ( own || g_qdisk.replay_protect ) ? 1 : 0;
    qdisk_apply_readonly ( );
}


void qdisk_reopen ( void ) {
    const int protect = g_qdisk.replay_protect;
    qdisk_close ( );
    qdisk_open ( );
    if ( protect ) qdisk_set_replay_protect ( 1 );
}


/**
 * @brief Jiný zapisovatel souboru obrazu hlavní mechaniky (E25 P2, E25b H3).
 * @return Anglický popis zapisovatele (RAM disk, FDD, druhá mechanika karty),
 *         NULL = žádný nebo obraz není ze souboru.
 * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
 */
static const char *qdisk_other_writer ( void ) {
    if ( !g_qdisk.handler_valid || !g_qdisk.file_backed ) return NULL;
    const char *who = mediafile_writer_find ( &g_qdisk.fileid, MEDIAFILE_SUBSYS_QDISK );
    if ( !who && s_qdisk_aux.handler_valid && s_qdisk_aux.storage_mode != QDISK_STORAGE_DISCARD
         && fdc_fileid_same ( &s_qdisk_aux.fileid, &g_qdisk.fileid ) ) {
        who = "the second Quick Disk drive of the card";
    };
    return who;
}


/**
 * @brief Označuje `filename` hlavní mechaniky soubor, ze kterého byl obraz načten?
 *
 * Stejné porovnání identity jako pojistka uložení (qdisk_save_target_ok()),
 * ale bez zprávy uživateli: identita souboru `filename` zjištěná teď proti
 * identitě uložené při vložení (`fileid`). Načtení snapshotu záznamu vstupů
 * přepisuje `filename` jménem ze snapshotu bez nového vložení (snap_qdisk.c),
 * takže jméno může ukazovat na jiný soubor než ten, jehož obsah mechanika drží.
 *
 * @return 1 = tentýž soubor; 0 = jiný soubor nebo obraz, který ze souboru
 *         nepochází (`file_backed == 0`).
 * @pre Platný handler. Emu vlákno pod device_state_lock() nebo zásah device_request.
 * @note Stav mechaniky nemění.
 */
static int qdisk_filename_is_loaded_file ( void ) {
    if ( !g_qdisk.file_backed ) return 0;
    st_FDC_FILEID target;
    fdc_fileid_init ( &target, g_qdisk.filename );
    const int same = fdc_fileid_same ( &g_qdisk.fileid, &target ) ? 1 : 0;
    fdc_fileid_clear ( &target );
    return same;
}
#endif


void qdisk_store_write_protected_pref ( int value ) {
    cfgelement_set_bool_value ( g_elm_wrprt, value ? 1 : 0 );
}


/**
 * @brief Nastaví ochranu proti zápisu podle volby uživatele (menu, MCP).
 *
 * Volbu uloží do nastavení (`mz1f11_write_protected`) a bez nového vložení
 * přepočítá efektivní `readonly` (status i handler). Zrušení ochrany
 * u obrazu ze souboru, do kterého zapisuje jiné médium (mechanika chráněná
 * volbou uživatele se jako zapisovatel nepočítá, takže soubor mezitím mohl
 * převzít jiný; E25 P2, E25b H3), se odmítne celé: volba v nastavení ani
 * mechanika se nezmění. Zrušení ochrany bez jiného zapisovatele ruší
 * i ochranu kvůli sdílení (`shared_readonly`), jako u FDD.
 *
 * Převzetí zápisu (E26 N16): chráněná mechanika soubor nezapisovala a jiné
 * médium ho mezitím mohlo změnit. Mechanika v režimu CACHED, která přechází
 * z ochrany na zápis, proto kopii v paměti nejdřív načte znovu ze souboru
 * (mediafile_reload_memory_copy()); když soubor nejde přečíst nebo má jinou
 * délku, zrušení se odmítne celé (nastavení ani mechanika se nezmění).
 * Odmítne se také, když `filename` neoznačuje soubor, ze kterého byl obraz
 * načten (E26b R3, qdisk_filename_is_loaded_file()): nové načtení by kopii
 * nahradilo obsahem jiného souboru.
 *
 * Zapnutí ochrany zapisující mechaniky s obrazem ze souboru (E27 N17)
 * nejdřív uloží čekající změny kopie CACHED (qdisk_sync_drive()); když
 * uložení selže, nezmění se nic. Obraz, který ze souboru nepochází
 * (přehrání vstupů), nemá kam ukládat a chrání se bez uložení. Nové
 * načtení při zrušení ochrany se týká jen kopie bez vlastních neuložených
 * změn. Zrušení ochrany obrazu DIRECT otevřeného jen pro čtení
 * (E27 N18) nejdřív otevře týž soubor pro zápis a teprve pak vymění handle;
 * když soubor pro zápis otevřít nejde, nezmění se nic. Mechanika chráněná
 * souborem jen pro čtení (`fs_readonly`) nic nepřebírá: zrušení jen uloží
 * volbu uživatele a ochrana souborem zůstane (E27b T1).
 * @param value 1 = chránit, 0 = zrušit ochranu uživatele.
 * @return 0 = provedeno; -1 = odmítnuto (soubor zapisuje jiné médium);
 *         -2 = odmítnuto (soubor obrazu nejde znovu načíst); -3 = odmítnuto
 *         (jméno označuje jiný soubor, než ze kterého byl obraz načten);
 *         -6 = odmítnuto (čekající změny nejde uložit); -7 = odmítnuto
 *         (obraz DIRECT nejde otevřít pro zápis).
 * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
 * Chrání-li mechaniku jen přehrání záznamu vstupů (`replay_protect`), zrušení
 * ochrany zruší právě tento důvod: soubor drží mechanika jako zapisovatel
 * celou dobu, není co načítat ani převzít.
 * @post Při 0: `user_readonly` = value; `readonly` = user || fs || shared ||
 *       replay_protect, po zrušení ochrany je `replay_protect` 0.
 */
int qdisk_set_write_protected ( int value ) {
    int new_user_ro = value ? 1 : 0;

#ifdef COMPILE_FOR_EMULATOR
    if ( !new_user_ro && g_qdisk.replay_protect && !qdisk_own_readonly ( ) ) {
        qdisk_store_write_protected_pref ( 0 );
        qdisk_set_replay_protect ( 0 );
        return 0;
    };
    if ( new_user_ro && !g_qdisk.readonly && g_qdisk.file_backed ) {
        /* Zapnutí ochrany zapisující mechaniky je zásah, který ukládá
         * (E27 N17): chráněná mechanika kopii už neuloží (ani při vysunutí)
         * a zrušení ochrany ji může načíst znovu. Čekající změny CACHED se
         * proto uloží předem; když to nejde, nezmění se nic. DIRECT
         * a DISCARD nemají co ukládat (qdisk_sync_drive() projde). */
        if ( !qdisk_sync_drive ( ) ) {
            fprintf ( stderr, "Quick Disk: the image '%s' could not be saved; the protection is not changed\n",
                      g_qdisk.filename );
            return -6;
        };
    };
    if ( !new_user_ro ) {
        const char *who = qdisk_other_writer ( );
        if ( who ) {
            fprintf ( stderr, "Quick Disk: the image is written by %s; it stays write-protected\n", who );
            return -1;
        };
        /* Převzetí zápisu (E26 N16): chráněná mechanika zapisovatelem nebyla,
         * soubor mezitím mohl změnit jiný zapisovatel. Kopie v paměti, která
         * se celá ukládá (CACHED), se proto nejdřív načte znovu ze souboru;
         * když to nejde, mechanika zůstane chráněná a volba se neuloží. */
        /* Kopie s vlastními neuloženými změnami se nenačítá (E27 N17):
         * zapnutí ochrany je uložilo, takže tu nastanou jen výjimečně
         * (kopie, kterou nešlo uložit dřív) a nové načtení by je zahodilo. */
        if ( g_qdisk.readonly && !g_qdisk.fs_readonly && !g_qdisk.external_readonly
             && g_qdisk.handler_valid && g_qdisk.file_backed
             && ( g_qdisk.handler.type == HANDLER_TYPE_MEMORY ) && ( g_qdisk.storage_mode == QDISK_STORAGE_CACHED )
             && !g_qdisk.handler.spec.memspec.updated ) {
            st_HANDLER_MEMSPC *ms = &g_qdisk.handler.spec.memspec;
            /* Jméno musí označovat soubor, ze kterého byl obraz načten
             * (E26b R3): po snapshotu záznamu vstupů může ukazovat jinam a
             * nové načtení by kopii tiše nahradilo cizím obrazem. */
            if ( !qdisk_filename_is_loaded_file ( ) ) {
                fprintf ( stderr, "Quick Disk: the drive refers to '%s', not the file the image was loaded from; it stays write-protected\n",
                          g_qdisk.filename );
                return -3;
            };
            if ( g_qdisk.external_container ) {
                if ( fdc_fileprint_file_changed ( &g_qdisk.fileprint, g_qdisk.filename ) ) {
                    gchar *container = NULL;
                    gsize container_size = 0;
                    uint8_t *logical = NULL;
                    size_t logical_size = 0;
                    mz_qd_image_profile_t profile;
                    const mz_qd_image_error_t status = qdisk_read_external ( g_qdisk.filename, &container,
                        &container_size, &logical, &logical_size, &profile );
                    const int valid = status == MZ_QD_IMAGE_OK && logical_size <= ms->size
                        && profile.format == g_qdisk.external_profile.format
                        && mz_qd_image_can_rewrite ( (const uint8_t *)container, container_size,
                                                     logical, logical_size, &profile );
                    if ( valid ) {
                        memset ( ms->ptr, 0, ms->size );
                        memcpy ( ms->ptr, logical, logical_size );
                        g_free ( g_qdisk.external_container );
                        g_qdisk.external_container = (uint8_t *)container;
                        g_qdisk.external_profile = profile;
                        fdc_fileprint_data ( &g_qdisk.fileprint, container, container_size );
                    } else g_free ( container );
                    free ( logical );
                    if ( !valid ) return -2;
                }
            } else if ( 0 != mediafile_reload_memory_copy ( ms->ptr, ms->size, g_qdisk.filename ) ) {
                fprintf ( stderr, "Quick Disk: the image '%s' cannot be read again; it stays write-protected\n",
                          g_qdisk.filename );
                return -2;
            };
            if ( !g_qdisk.external_container ) fdc_fileprint_data ( &g_qdisk.fileprint, ms->ptr, ms->size );
            ms->updated = 0;
        };
        /* Převzetí v DIRECT (E27 N18): obraz otevřený jen pro čtení (vložený
         * chráněný nebo kvůli sdílení) by po změně příznaků zápis programu
         * tiše odmítal. Soubor se proto nejdřív otevře pro zápis; teprve
         * po úspěchu se handle vymění a změní stav i INI. Když to nejde
         * (soubor jen pro čtení, zamčený, smazaný), mechanika zůstane
         * chráněná a čte dál dosavadním handlem. Mechaniku, kterou chrání
         * soubor jen pro čtení (`fs_readonly`, zjištěno při vložení),
         * zrušení ochrany uživatele nepřebírá: volba se jen uloží a mechanika
         * zůstane chráněná souborem (E27b T1, jako CACHED). */
        if ( g_qdisk.handler_valid && !g_qdisk.fs_readonly && ( g_qdisk.handler.type == HANDLER_TYPE_FILE )
             && ( g_qdisk.handler.spec.filespec.open_mode == FILE_DRIVER_OPMODE_RO ) ) {
            if ( !qdisk_filename_is_loaded_file ( ) ) {
                fprintf ( stderr, "Quick Disk: the drive refers to '%s', not the file the image was loaded from; it stays write-protected\n",
                          g_qdisk.filename );
                return -3;
            };
            FILE *rw = g_fopen ( g_qdisk.filename, "r+b" );
            if ( !rw ) {
                fprintf ( stderr, "Quick Disk: the image '%s' cannot be opened for writing; it stays write-protected\n",
                          g_qdisk.filename );
                return -7;
            };
            st_HANDLER_FILESPC *fs = &g_qdisk.handler.spec.filespec;
            if ( fs->fh ) fclose ( fs->fh );
            fs->fh = rw;
            fs->open_mode = FILE_DRIVER_OPMODE_RW;
            g_qdisk.fs_readonly = 0;
        };
    };
#endif

    /* Persist user pref do CFGELM - jinak by se po restartu emu ztratila
     * (uložení INI při ukončení - sběr cfgmain_exit_core(), zápis
     * cfgmain_exit_finish() - ukládá jen CFGELM hodnoty, ne pole
     * g_qdisk). */
    cfgelement_set_bool_value ( g_elm_wrprt, new_user_ro );

#ifdef COMPILE_FOR_EMULATOR
    /* Faze 2: re-eval effective readonly bez remountu.
     *
     * Pozor: pri user_ro=0 muze byt fs_readonly stale 1 (soubor na disku
     * je write-protected) - effective readonly zustane 1 a user to vidi
     * v UI jako [FS R/O] label. */
    g_qdisk.user_readonly = new_user_ro;
    /* zrušení ochrany bez jiného zapisovatele (ověřeno výše) ruší i ochranu
     * kvůli sdílení, jako fdc_drive_set_write_protect() */
    if ( !new_user_ro ) {
        g_qdisk.shared_readonly = 0;
        g_qdisk.replay_protect = 0;
    };
    g_qdisk.readonly = ( qdisk_own_readonly ( ) || g_qdisk.replay_protect ) ? 1 : 0;
    qdisk_apply_readonly ( );
#else
    /* Unicard FW build: 3-state pole nejsou - fallback na puvodni full
     * remount, aby fopen() prebral novy open_mode. */
    if ( g_qdisk.status & QDSTS_IMG_READY ) {
        qdisk_close ( );
        qdisk_open ( );
    };
#endif
    return 0;
}


/* Při ukončení je potřeba uzavřít všechny otevřené soubory. V emulátoru bez
 * ukládání (rc-save E2b): poslední pokus o uložení udělala příprava ukončení
 * (media_exit_at_exit()). */
void qdisk_exit ( void ) {
#ifdef COMPILE_FOR_EMULATOR
    qdisk_release ( );
    qdisk_aux_close ( );
    if ( g_qdisk.ui_std_filepath != NULL ) {
        g_free ( g_qdisk.ui_std_filepath );
        g_qdisk.ui_std_filepath = NULL;
    };

    if ( g_qdisk.ui_virt_filepath != NULL ) {
        g_free ( g_qdisk.ui_virt_filepath );
        g_qdisk.ui_virt_filepath = NULL;
    };
#else
    qdisk_close ( );
#endif
}


void qdisk_init ( void ) {
    memset ( &g_qdisk, 0x00, sizeof ( st_QDISK ) );
    g_qdisk.channel[0].name = 'A';
    g_qdisk.channel[1].name = 'B';
    qdisk_drive_reset ( );
    g_qdisk.mzf_fp = NULL;
#ifdef COMPILE_FOR_EMULATOR
    g_qdisk.ui_std_filepath = g_new0 ( char, 1 );
    g_qdisk.ui_virt_filepath = g_new0 ( char, 1 );
#endif

    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, "QDISK" );

    CFGELM *elm;
    elm = cfgmodule_register_new_element ( cmod, "mz1f11_connected", CFGENTYPE_BOOL, QDISK_CONNECTED );
    cfgelement_set_handlers ( elm, (void*) &g_qdisk.connected, (void*) &g_qdisk.connected );

    /* Default QD = Unicard Boot Loader na všech platformách. Po
     * implementaci dual-FW + SC3SROM mzfloader + V2.11b managery
     * per-mzarch je Unicard funkční na MZ-800, MZ-700 i MZ-1500
     * hned po fresh installu (= UNICARD modul má default "connected"
     * pro všechny). User s ini si zachová vlastní volbu. */
    int default_qdisk_type = QDISK_TYPE_UNICARD;
    elm = cfgmodule_register_new_element ( cmod, "mz1f11_type", CFGENTYPE_KEYWORD, default_qdisk_type,
                                           QDISK_TYPE_IMAGE, "STANDARD",
                                           QDISK_TYPE_VIRTUAL, "VIRTUAL",
                                           QDISK_TYPE_UNICARD, "UNICARD",
                                           -1 );
    cfgelement_set_handlers ( elm, (void*) &g_qdisk.type, (void*) &g_qdisk.type );

    g_elm_std_fp = cfgmodule_register_new_element ( cmod, "mz1f11_std_filepath", CFGENTYPE_TEXT, "" );
    g_elm_virt_fp = cfgmodule_register_new_element ( cmod, "mz1f11_virtual_filepath", CFGENTYPE_TEXT, "" );
    g_elm_wrprt = cfgmodule_register_new_element ( cmod, "mz1f11_write_protected", CFGENTYPE_BOOL, 0 );
#ifdef COMPILE_FOR_EMULATOR
    /* Fáze 3: persistentní volba storage mode pro IMAGE / UNICARD. UC FW
     * build storage mode nezná (FS_LAYER cesta je vždy ekvivalent DIRECT). */
    g_elm_storage_mode = cfgmodule_register_new_element ( cmod, "mz1f11_storage_mode", CFGENTYPE_TEXT, "cached" );
#endif

    cfgmodule_parse ( cmod );
    cfgmodule_propagate ( cmod );

#ifdef COMPILE_FOR_EMULATOR
    /* Fáze 2: init 3-state R/O polí. user_readonly se inicializuje z CFGELM
     * (= persistentní user pref). fs_readonly a effective readonly se
     * dopočtou až v qdisk_open_image() po naplnění filename. */
    g_qdisk.user_readonly = cfgelement_get_bool_value ( g_elm_wrprt ) ? 1 : 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.readonly = 0;

    /* Fáze 3: init storage_mode z perzistentního INI klíče. Skutečnou volbu
     * driveru provede qdisk_open_image() (čte g_elm_storage_mode znovu pro
     * případ runtime switche). */
    g_qdisk.storage_mode = qdisk_parse_storage_mode ( cfgelement_get_text_value ( g_elm_storage_mode ) );
#endif

    qdisk_open ( );
}


/**
 * @brief Konec média pro čtení a zápis přes SIO: délka stopy QDF, jinak QDISK_IMAGE_MAX_SIZE.
 * @param q Mechanika.
 */
#ifdef COMPILE_FOR_EMULATOR
#define QD_MEDIUM_END( q ) ( ( q )->track ? ( q )->track_len : QDISK_IMAGE_MAX_SIZE )
/** @brief 1 = médium mechaniky je stopa QDF (st_QDISK::track). */
#define QD_IS_TRACK( q ) ( ( q )->track != 0 )
/** @brief Offset bajtu pod hlavou v médiu (u stopy QDF za hlavičkou souboru). */
#define QD_MEDIUM_OFFSET( q ) ( ( q )->track_base + ( q )->image_position )
#else
#define QD_MEDIUM_END( q ) ( QDISK_IMAGE_MAX_SIZE )
#define QD_IS_TRACK( q ) ( 0 )
#define QD_MEDIUM_OFFSET( q ) ( ( q )->image_position )
#endif


/**
 * @brief Je Write Gate mechaniky otevřený (RTS kanálu A, WR5 bit 1)?
 *
 * Vývod /RTSA obvodu SIO vede přes invertor na signál WRGA mechaniky a bez
 * něj stojí i takt vysílače (schéma MZ-1F11, manuál s. 10): se samotným
 * Tx Enable (WR5 bit 3) se na disk nic nezapíše. Platí i pro Quick Disk
 * z adresáře. Quick Disk karty Unicard RTS nemá: její firmware (emu_QD.c,
 * emu_QD_write()) datový bajt zapíše bez ohledu na WR5, proto je tam vždy
 * otevřený.
 * @param q Mechanika.
 * @return 1 = otevřený, 0 = zavřený.
 */
static int qd_write_gate ( const st_QDISK *q ) {
    if ( q->type == QDISK_TYPE_UNICARD ) return 1;
    return ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_5 ] & 0x02 ) ? 1 : 0;
}


#ifdef COMPILE_FOR_EMULATOR
/**
 * @brief Hodiny mechaniky Quick Disk, ze kterých plyne bitová rychlost stopy (Hz).
 *
 * 6,5 MHz / 64 = 101 562,5 bit/s, tedy 12 695 B/s (dokumentace VirtuaQD,
 * rešerše qd-lib `00-RESERSE.md`; báze `hw/15-quick-disk.md` uvádí asi
 * 100 kbit/s). Mezery ROM s tím sedí na obrazech z atlasu (220 ms = 2 793 B,
 * v obrazech 2 795 B). Na stroji neměřeno, `[neověřeno]`; pro MZ-1500 se
 * bere tatáž rychlost (hodiny mechaniky na krystalu počítače nezávisí,
 * `(hypotéza)`).
 */
#define QD_TRACK_CLOCK_HZ 6500000u
/** @brief Hodin mechaniky na jeden znak stopy (dělič 64 na bit krát 8 bitů). */
#define QD_TRACK_CLOCKS_PER_BYTE 512u

/**
 * @brief Hloubka FIFO přijímače Z80 SIO ve znacích.
 *
 * Při zapnutém příjmu (WR3 bit 0) přijímač podrží tolik posledních znaků,
 * i když program chvíli nečte (qd_track_sync()). Zdroj: Zilog UM0081
 * (Z80 CPU Peripherals User Manual, UM008101-0601), oddíl Data Path, s. 223:
 * "three 8-bit buffer registers in a FIFO" (báze
 * `manuals/chip/src/z80/um0081.pdf`). Bez FIFO by ROM ztrácela bajt mezi
 * @SYNL2 a čtením délky bloku (prodleva asi 1 600 taktů GDG, znak trvá
 * 1 397).
 */
#define QD_TRACK_RX_FIFO 3u

/** @brief Jednotek osy qd_track_now() na jeden takt GDG (qd_track_units()). */
static uint64_t s_qd_tick_u;
/** @brief Jednotek osy qd_track_now() na jeden znak stopy (qd_track_units()). */
static uint64_t s_qd_byte_u;


/**
 * @brief Spočte jednotky osy času stopy (jednou).
 *
 * Osa je takty GDG krát s_qd_tick_u; znak trvá s_qd_byte_u jednotek. Obě
 * čísla jsou GDGCLK_REAL_BASE * 512 a 6 500 000 vydělená největším
 * společným dělitelem, takže délka znaku je celé číslo a čas se nezaokrouhluje
 * (MZ-800: takt 8125, znak 11 350 064; osa přeteče po asi 4 letech běhu).
 */
static void qd_track_units ( void ) {
    if ( s_qd_byte_u ) return;
    uint64_t a = ( uint64_t ) GDGCLK_REAL_BASE * QD_TRACK_CLOCKS_PER_BYTE;
    uint64_t b = QD_TRACK_CLOCK_HZ;
    uint64_t x = a, y = b;
    while ( y ) {
        uint64_t t = x % y;
        x = y;
        y = t;
    };
    s_qd_tick_u = b / x;
    s_qd_byte_u = a / x;
}


/**
 * @brief Teď na ose času stopy (takty GDG od startu emulátoru, gdg_get_total_ticks()).
 * @return Čas v jednotkách osy (qd_track_units()).
 * @pre Emu vlákno.
 */
static uint64_t qd_track_now ( void ) {
    qd_track_units ( );
    return gdg_get_total_ticks ( ) * s_qd_tick_u;
}


/**
 * @brief Režim vysílače nad stopou podle registrů SIO, motoru a obrazu.
 *
 * Jako zápis obrazu MZQ (qd_disk_writeable(), qd_sio_write()): bez obrazu,
 * bez motoru (WR5 B bit 7) nebo s vypnutým vysílačem (WR5 A bit 3) se
 * nevysílá; WR5 A bit 4 s otevřeným Write Gate (qd_write_gate()) je BREAK;
 * bit 1 (RTS) bez BREAK je vysílání s daty a znaky synchronizace; vysílač
 * bez RTS (i s BREAK, hodnota 18h) jen nechá hlavu jet
 * (hlava se po stopě pohybuje, i když nic nepíše: tak ROM po rozběhu
 * motoru čeká 160 ms před BREAK a blok s počtem souborů leží za 4 824 B).
 * Ochrana proti zápisu režim nemění (hlava jede, qd_track_put() nepíše).
 * @param q Mechanika.
 * @return en_QDISK_TX_MODE.
 */
static en_QDISK_TX_MODE qd_track_tx_mode ( const st_QDISK *q ) {
    if ( 0 == ( q->status & QDSTS_IMG_READY ) ) return QDISK_TX_OFF;
    if ( ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) == 0x00 ) return QDISK_TX_OFF;
    uint8_t wr5 = q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_5 ];
    if ( ( wr5 & 0x08 ) == 0x00 ) return QDISK_TX_OFF;
    if ( ( wr5 & 0x10 ) && qd_write_gate ( q ) ) return QDISK_TX_BREAK;
    if ( wr5 & 0x02 ) return QDISK_TX_SYNC;
    return QDISK_TX_MOVE;
}


/**
 * @brief Znak pod hlavou při zápisu do stopy: zapíše ho a posune hlavu.
 *
 * Za koncem stopy nedělá nic (hlava zůstane na konci). Do média se píše jen
 * s připraveným, nechráněným obrazem (`write` != 0); jinak hlava jen jede.
 * Zápis zaznamená qd_note_write().
 * @param q Mechanika v režimu stopy.
 * @param value Bajt.
 * @param write 1 = zapsat, 0 = jen posunout hlavu.
 */
static void qd_track_put ( st_QDISK *q, uint8_t value, int write ) {
    if ( q->image_position >= q->track_len ) return;
    if ( write && q->handler_valid && ( q->status & QDSTS_IMG_READY ) && !( q->status & QDSTS_IMG_READONLY ) ) {
        qd_note_write ( q );
        if ( EXIT_SUCCESS != generic_driver_write ( &q->handler, QD_MEDIUM_OFFSET ( q ), &value, 1 ) ) {
            DBGPRINTF ( DBGERR, "generic_driver_write() error: %s\n",
                        generic_driver_error_message ( &q->handler, q->handler.driver ) );
            baseui_error ( "generic_driver_write error: %s",
                           generic_driver_error_message ( &q->handler, q->handler.driver ) );
        };
    };
    q->image_position++;
}


/**
 * @brief Doběh vysílače do okamžiku `now`: znaky, které hlava od posledně minula.
 *
 * BREAK: celé znaky nul od `tx_time` (zbytek času zůstane v `tx_time`).
 * Ostatní režimy: každý znak, který začal před `now` (i rozpracovaný):
 * nejdřív čekající CRC vysílače (nižší bajt, vyšší bajt; vyšle ho SIO samo,
 * když po datech nepřijde další bajt), pak znaky nečinnosti WR6 / WR7.
 * QDISK_TX_MOVE nečinnost nepíše (hlava jen jede), CRC jen s otevřeným
 * Write Gate (qd_write_gate(), tedy jen na kartě Unicard). Za koncem stopy
 * čas běží dál a nic se nepíše; čekající CRC se zahodí.
 * @param q Mechanika v režimu stopy.
 * @param now Čas na ose qd_track_now().
 */
static void qd_track_tx_catchup ( st_QDISK *q, uint64_t now ) {
    st_QDISK_TRACK_IO *t = &q->tio;
    if ( ( t->tx_mode == QDISK_TX_OFF ) || ( t->tx_time >= now ) ) return;
    qd_track_units ( );
    uint64_t span = now - t->tx_time;
    uint64_t chars = span / s_qd_byte_u;
    if ( ( t->tx_mode != QDISK_TX_BREAK ) && ( span % s_qd_byte_u ) ) chars++;
    t->tx_time += chars * s_qd_byte_u;

    uint32_t room = ( q->image_position < q->track_len ) ? ( q->track_len - q->image_position ) : 0;
    uint64_t emit = ( chars < room ) ? chars : room;
    for ( uint64_t i = 0; i < emit; i++ ) {
        if ( t->tx_mode == QDISK_TX_BREAK ) {
            qd_track_put ( q, 0x00, 1 );
        } else if ( t->tx_crc_pending ) {
            uint8_t v = ( t->tx_crc_pending == 2 ) ? ( uint8_t ) ( t->tx_crc & 0xff ) : ( uint8_t ) ( t->tx_crc >> 8 );
            t->tx_crc_pending--;
            qd_track_put ( q, v, qd_write_gate ( q ) );
        } else {
            uint8_t v = q->channel[ QDSIO_CHANNEL_A ].Wreg[ t->tx_sync_next ? QDSIO_REGADDR_7 : QDSIO_REGADDR_6 ];
            t->tx_sync_next ^= 1;
            qd_track_put ( q, v, ( t->tx_mode == QDISK_TX_SYNC ) ? 1 : 0 );
        };
    };
    if ( chars > emit ) t->tx_crc_pending = 0;
}


/**
 * @brief Doběh hlavy stopy do teď (před každou obsluhou portu SIO).
 *
 * S vysílačem: qd_track_tx_catchup(). Při čtení (`rx_run`): hlava jede
 * s časem i bez čtení dat. Znaky, které od `rx_time` celé minula, jsou
 * pro program ztracené, kromě QD_TRACK_RX_FIFO posledních, které při
 * zapnutém příjmu (WR3 bit 0) drží FIFO přijímače SIO. S vypnutým příjmem
 * se ztratí všechny: tak ROM po čekání (@SYNL2 110 ms nebo 2 ms před
 * hunt, WR3 = 0D0h) nezachytí znaky synchronizace na konci předchozího
 * bloku, stejně jako na stroji. Čte-li program rychleji než stopa (emulace
 * hlásí znak v bufferu vždy, RR0 bit 0), polohu určuje čtení
 * (qd_track_rx_consumed()) a hlava nikdy nezaostává.
 * @param q Mechanika (u MZQ nic).
 */
static void qd_track_sync ( st_QDISK *q ) {
    if ( !QD_IS_TRACK ( q ) ) return;
    st_QDISK_TRACK_IO *t = &q->tio;
    if ( t->tx_mode != QDISK_TX_OFF ) {
        qd_track_tx_catchup ( q, qd_track_now ( ) );
    } else if ( t->rx_run ) {
        uint64_t now = qd_track_now ( );
        if ( now > t->rx_time ) {
            uint64_t n = ( now - t->rx_time ) / s_qd_byte_u;
            /* FIFO přijímače drží poslední znaky, jen když příjem běží */
            if ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_3 ] & 0x01 ) {
                n = ( n > QD_TRACK_RX_FIFO ) ? ( n - QD_TRACK_RX_FIFO ) : 0;
            };
            if ( n ) {
                t->rx_time += n * s_qd_byte_u;
                if ( q->image_position < q->track_len ) {
                    uint64_t room = q->track_len - q->image_position;
                    q->image_position += ( uint32_t ) ( ( n < room ) ? n : room );
                };
            };
        };
    };
}


/**
 * @brief Čtení posunulo hlavu stopy: od teď jede s časem z nové polohy.
 * @param q Mechanika v režimu stopy.
 */
static void qd_track_rx_consumed ( st_QDISK *q ) {
    if ( q->tio.rx_run ) q->tio.rx_time = qd_track_now ( );
}


/**
 * @brief Přepočte režim vysílače a pohyb hlavy při čtení po zápisu do registru SIO.
 *
 * Doběh do teď musí proběhnout předem (qd_track_sync()). Nový běh
 * vysílače (z vypnutého, do BREAK a z BREAK) začíná teď; přechod mezi
 * vysíláním s RTS a bez něj drží rytmus znaků. Hlava při čtení začne jet
 * s časem teď (rozběh motoru, konec vysílání).
 * @param q Mechanika (u MZQ nic).
 */
static void qd_track_tx_update ( st_QDISK *q ) {
    if ( !QD_IS_TRACK ( q ) ) return;
    st_QDISK_TRACK_IO *t = &q->tio;
    en_QDISK_TX_MODE mode = qd_track_tx_mode ( q );
    if ( mode != ( en_QDISK_TX_MODE ) t->tx_mode ) {
        if ( ( mode != QDISK_TX_OFF ) && ( ( t->tx_mode == QDISK_TX_OFF ) || ( t->tx_mode == QDISK_TX_BREAK ) || ( mode == QDISK_TX_BREAK ) ) ) {
            t->tx_time = qd_track_now ( );
            t->tx_sync_next = 0;
        };
        t->tx_mode = ( uint8_t ) mode;
    };
    uint8_t run = ( ( mode == QDISK_TX_OFF ) && ( q->status & QDSTS_IMG_READY )
                    && ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) ) ? 1 : 0;
    if ( run && !t->rx_run ) t->rx_time = qd_track_now ( );
    t->rx_run = run;
}


/**
 * @brief Datový bajt vysílače do stopy (zápis do datového registru kanálu A).
 *
 * Bez vysílače nic (jako qd_disk_writeable() u MZQ); se zavřeným Write Gate
 * (qd_write_gate()) hlava znak jen mine. Bajt jde za poslední
 * vyslaný znak, nejdřív teď; počítá se do CRC vysílače a po něm čeká CRC
 * (vyšle ho doběh, když další bajt nepřijde včas).
 * @param q Mechanika v režimu stopy (doběh do teď proběhl).
 * @param value Bajt.
 */
static void qd_track_tx_data ( st_QDISK *q, uint8_t value ) {
    st_QDISK_TRACK_IO *t = &q->tio;
    if ( t->tx_mode == QDISK_TX_OFF ) return;
    uint64_t now = qd_track_now ( );
    if ( t->tx_time < now ) t->tx_time = now;
    qd_track_put ( q, value, qd_write_gate ( q ) );
    t->tx_time += s_qd_byte_u;
    t->tx_crc = qd_crc16_update ( t->tx_crc, value );
    t->tx_crc_pending = 2;
}


/**
 * @brief Je vysílací buffer stopy volný (RR0 bit 2)?
 *
 * Volný, dokud se vysílá nejvýš jeden znak (buffer a posuvný registr SIO):
 * ROM na tento bit čeká před každým bajtem, takže zapisuje rychlostí stopy.
 * @param q Mechanika v režimu stopy.
 * @return 1 = volný.
 */
static int qd_track_tx_ready ( const st_QDISK *q ) {
    if ( q->tio.tx_mode == QDISK_TX_OFF ) return 1;
    return ( q->tio.tx_time <= qd_track_now ( ) + s_qd_byte_u ) ? 1 : 0;
}


/**
 * @brief Přijímač stopy přeskočí znaky synchronizace pod hlavou (Sync Character Load Inhibit).
 *
 * Volá se při čtení RR0 mimo hunt s WR3 bit 0 a bit 1: znaky shodné s WR6
 * nebo WR7 se do bufferu nenačtou, hlava zůstane na prvním jiném znaku.
 * ROM tak za nalezenou synchronizací přeskočí zbytek řady 16h (@SYNL2
 * zapisuje WR3 = 0C3h, pak 0C9h a čte značku). UM0081 s. 283 (WR3 D1):
 * "Sync characters preceding the message (leading sync characters) are
 * not loaded into the receive buffers". Že se porovnává s WR6 i WR7, je
 * `(hypotéza)`; v ROM jsou oba 16h.
 * @param q Mechanika v režimu stopy.
 */
static void qd_track_rx_skip_sync ( st_QDISK *q ) {
    const st_QDSIO_CHANNEL *ch = &q->channel[ QDSIO_CHANNEL_A ];
    if ( !q->handler_valid ) return;
    while ( q->image_position < q->track_len ) {
        uint8_t b;
        if ( EXIT_SUCCESS != generic_driver_read ( &q->handler, QD_MEDIUM_OFFSET ( q ), &b, 1 ) ) return;
        if ( ( b != ch->Wreg[ QDSIO_REGADDR_6 ] ) && ( b != ch->Wreg[ QDSIO_REGADDR_7 ] ) ) return;
        q->image_position++;
    };
}


/**
 * @brief Přijatý znak do CRC přijímače stopy (při WR3 bit 3, Rx CRC Enable).
 *
 * CRC se počítá se zpožděním o jeden znak: RR1 bit 6 hlásí CRC všech
 * přijatých znaků kromě posledního. UM0081 s. 251: výsledek v RR1 D6
 * platí se zpožděním ("After D is in the buffer, the CRC Error bit shows
 * the result of the comparison through character B"). ROM (@QDCRC) po
 * datech přečte tři bajty (CRC a znak za ním), počká na další znak v
 * bufferu (RR0 bit 0) a teprve pak čte RR1, tedy výsledek přes druhý bajt
 * CRC. Emulace hlásí znak v bufferu vždy, proto se zpoždění počítá od
 * čtení programem; pro postup ROM dává tentýž výsledek, jiné pořadí čtení
 * se může lišit `(hypotéza)`.
 * @param q Mechanika v režimu stopy.
 * @param value Přijatý znak.
 */
static void qd_track_rx_byte ( st_QDISK *q, uint8_t value ) {
    st_QDISK_TRACK_IO *t = &q->tio;
    if ( ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_3 ] & 0x08 ) == 0x00 ) return;
    if ( t->rx_have_last ) t->rx_crc = qd_crc16_update ( t->rx_crc, t->rx_last );
    t->rx_last = value;
    t->rx_have_last = 1;
}


/**
 * @brief Srovná stav stopy mechaniky s registry SIO po načtení stavu.
 * @param q Mechanika (g_qdisk nebo s_qdisk_aux).
 * @param have_tio Nenula = `q->tio` je načtené; nula = vynulovat.
 * @post Režim vysílače a pohyb hlavy odpovídají registrům; nový běh začíná teď.
 */
static void qd_track_io_after_load ( st_QDISK *q, int have_tio ) {
    if ( !have_tio ) {
        memset ( &q->tio, 0, sizeof ( q->tio ) );
    };
    /* režim a pohyb hlavy podle registrů ze snapshotu; při rozdílu proti
     * uloženému režimu začne nový běh teď */
    qd_track_tx_update ( q );
}


void qdisk_track_io_after_load ( int have_tio ) {
    qd_track_io_after_load ( &g_qdisk, have_tio );
}
#endif


/**
 * @brief Přečte další bajt média pod hlavou mechaniky (obraz nebo virtuální disk).
 *
 * Jádro modelu sdílené hlavní (g_qdisk) a druhou mechanikou (qdisk_aux_*).
 * Virtuální větev projde jen hlavní mechanika (pomocné funkce qdisk_virt_*
 * pracují s g_qdisk).
 * @param q Mechanika.
 * @return Bajt; 0FFh bez obrazu, s vypnutým motorem nebo za koncem média.
 */
static uint8_t qd_read_from_drive ( st_QDISK *q ) {
    unsigned int readlen;
    /* 0FFh i tam, kde čtení souboru virtuálního disku selže (useknutý MZF) */
    uint8_t retval = 0xff;

    /* pokud neni pripojen img - jdeme pryc */
    if ( 0 == ( q->status & QDSTS_IMG_READY ) ) {
        return 0xff;
    };

    /* pokud nebezi motor - jdeme pryc */
    if ( ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) == 0x00 ) {
        return 0xff;
    };


    if ( QD_MEDIUM_END ( q ) <= q->image_position ) {
        if ( QD_MEDIUM_END ( q ) == q->image_position ) q->image_position++;
        return 0xff;
    };


    if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {

#ifdef COMPILE_FOR_EMULATOR
        retval = 0xff;
        if ( q->handler_valid ) {
            if ( EXIT_SUCCESS != generic_driver_read ( &q->handler, QD_MEDIUM_OFFSET ( q ), &retval, 1 ) ) {
                DBGPRINTF ( DBGERR, "generic_driver_read() error: %s\n",
                            generic_driver_error_message ( &q->handler, q->handler.driver ) );
                retval = 0xff;
            };
        };
        ( void ) readlen; /* unused v nove ceste */
#else
        FS_LAYER_FREAD ( q->image_fp, &retval, 1, &readlen );

        if ( 1 != readlen ) {
            DBGPRINTF ( DBGERR, "fread() error\n" );
        };
#endif

        q->image_position++;

    } else {

        retval = 0xff;

        static char CRC[] = "CRC";
        static char *crc_ptr = CRC;

        if ( q->image_position < 3 ) {
            printf ( "Err: read in sync area? (%d)\n", q->image_position );

        } else if ( q->image_position == 3 ) {
            /* konec synchronizacni znacky */
            retval = 0xa5;
            q->image_position++;

        } else if ( q->virt_status == QDISK_VRTSTS_QDHEADER ) {

            if ( q->image_position == 4 ) {
                /* probiha normalni cteni - razeni souboru bude takove, jak jsou ulozeny na disku (saved_filename nas nezajima) */
                q->virt_saved_filename[0] = 0x00;
                q->virt_files_count = qdisk_virt_scan_directory ( );
                //printf ( "QDISK VIRT: scan ( 0x%02x)\n", q->virt_files_count );
                retval = q->virt_files_count << 1;
                q->image_position++;
                crc_ptr = CRC;

            } else if ( q->image_position <= 7 ) {
                q->image_position++;
                retval = *crc_ptr++;
            };
            /* disk header je precten */

        } else if ( q->virt_status == QDISK_VRTSTS_FREE_FILEAREA ) {
            if ( q->image_position & 1 ) {
                retval = 0xaa;
                q->image_position = 4;
            } else {
                retval = 0x55;
                q->image_position = 5;
            };

        } else if ( q->virt_status == QDISK_VRTSTS_MZFHEAD ) {

            if ( 4 == q->image_position ) {
                /* mzf header sign */
                retval = 0x00;
                q->image_position++;

            } else if ( 6 >= q->image_position ) {
                /* mzf header size 0x0040 */
                retval = 0x40 * ( 6 - q->image_position );
                q->image_position++;

            } else if ( 70 >= q->image_position ) {
                /* hlavička souboru QD 64 B převedená z MZF (qdisk_virt_load_header()) */
                retval = q->virt_hdr [ q->image_position - 7 ];
                q->image_position++;
                crc_ptr = CRC;

            } else if ( 73 >= q->image_position ) {
                q->image_position++;
                retval = *crc_ptr++;
            };
            /* hlavicka je prectena */

        } else if ( q->virt_status == QDISK_VRTSTS_MZFBODY ) {

            if ( 4 == q->image_position ) {
                /* mzf body sign */
                retval = 0x05;
                q->image_position++;

            } else if ( 5 == q->image_position ) {
                /* mzf body size + 10 */
                retval = q->virt_mzfbody_size & 0xff;
                q->image_position++;

            } else if ( 6 == q->image_position ) {
                /* mzf body size + 10 */
                retval = ( q->virt_mzfbody_size >> 8 ) & 0xff;
                q->image_position++;

            } else if ( 7 == q->image_position ) {

                FS_LAYER_FREAD ( q->mzf_fp, &retval, 1, &readlen );

                if ( 1 != readlen ) {
                    DBGPRINTF ( DBGERR, "fread() error\n" );
                };

                q->virt_mzfbody_size--;
                if ( 0 == q->virt_mzfbody_size ) {
                    q->image_position++;
                    qdisk_virt_close_mzf ( );
                    crc_ptr = CRC;
                };

            } else if ( 10 >= q->image_position ) {

                retval = *crc_ptr++;
                q->image_position++;
            };
            /* telo precteno */
        };
    };

    //printf ( "\tread: ( %d, %d) = 0x%02x\n", q->virt_status, q->image_position - 1, retval );
    return retval;
}


/**
 * @brief Smí se teď na médium mechaniky zapisovat (obraz, bez ochrany, motor, vysílač kanálu A, Write Gate)?
 * @param q Mechanika.
 * @return 1 = ano, 0 = ne.
 */
static int qd_disk_writeable ( st_QDISK *q ) {

    /* pokud neni pripojen img - jdeme pryc */
    if ( 0 == ( q->status & QDSTS_IMG_READY ) ) {
        return 0;
    };

    /* pokud je img write protected - jdeme pryc */
    if ( q->status & QDSTS_IMG_READONLY ) {
        return 0;
    };

    /* pokud nebezi motor - jdeme pryc */
    if ( ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) == 0x00 ) {
        return 0;
    };

    /* pokud neni nastaven output mode - jdeme pryc */
    if ( ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_5 ] & 0x08 ) == 0x00 ) {
        return 0;
    };

    /* zavřený Write Gate mechaniky (RTS kanálu A) */
    return qd_write_gate ( q );
}


/**
 * @brief Zapíše bajt na médium pod hlavou mechaniky (qd_disk_writeable(), jinak nic).
 *
 * Zápis do obrazu zaznamená qd_note_write().
 * @param q Mechanika.
 * @param value Bajt.
 */
static void qd_write_into_drive ( st_QDISK *q, uint8_t value ) {
    unsigned len;

    if ( 0 == qd_disk_writeable ( q ) ) return;

    if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {

        if ( QDISK_IMAGE_MAX_SIZE <= q->image_position ) {
            if ( QDISK_IMAGE_MAX_SIZE == q->image_position ) q->image_position++;
            return;
        };

#ifdef COMPILE_FOR_EMULATOR
        if ( q->handler_valid ) {
            /* Zápis na médium (checkpoint záznamu vstupů, media_writes.h). */
            qd_note_write ( q );
            if ( EXIT_SUCCESS != generic_driver_write ( &q->handler, q->image_position, &value, 1 ) ) {
                DBGPRINTF ( DBGERR, "generic_driver_write() error: %s\n",
                            generic_driver_error_message ( &q->handler, q->handler.driver ) );
                baseui_error ( "generic_driver_write error: %s",
                               generic_driver_error_message ( &q->handler, q->handler.driver ) );
            };
        };
        ( void ) len; /* unused v nove ceste */
#else
        if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( q->image_fp, &value, 1, &len ) ) {
            DBGPRINTF ( DBGERR, "fwrite() error\n" );
        };
#endif

        q->image_position++;

    } else {

        /* Virtuální Quick Disk zapisuje soubory MZF hostitele a jeho stav
         * snapshot nenese: osa historie končí (replay.h, řez qdisk_virtual). */
        replay_hist_note_cut ( "qdisk_virtual" );

        //printf ( "\twrite: ( %d, %d) = 0x%02x\n", q->virt_status, q->image_position, value );

        if ( q->virt_status == QDISK_VRTSTS_QDHEADER ) {
            if ( q->image_position == 4 ) {
                if ( value == 0 ) {
                    //printf ( "Formating...\n" );
                    q->virt_status = QDISK_VRTSTS_FORMATING;
                } else {
                    /* bude probihat kontrolni cteni - saved_filename musi byt precten vzdy jako posledni! (nenulujeme jej) */
                    //printf ( "Write file done...\n" );
                    q->virt_files_count = qdisk_virt_scan_directory ( );
                    //printf ( "QDISK VIRT: scan ( 0x%02x)\n", q->virt_files_count );
                };
            };
            q->image_position++;

        } else if ( q->virt_status == QDISK_VRTSTS_WR_MZFHEAD ) {

            if ( ( q->image_position >= 7 ) && ( q->image_position < 71 ) ) {
                /* hlavička souboru QD 64 B; do MZF ji zapíše qdisk_virt_store_header() */
                q->virt_hdr [ q->image_position - 7 ] = value;
            };
            q->image_position++;

        } else if ( q->virt_status == QDISK_VRTSTS_WR_MZFBODY ) {

            if ( q->image_position <= 6 ) {

                if ( q->image_position == 5 ) {
                    q->virt_mzfbody_size = value;

                } else if ( q->image_position == 6 ) {
                    q->virt_mzfbody_size |= value << 8;
                };

                q->image_position++;

            } else {

                q->virt_mzfbody_size--;

                if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( q->mzf_fp, &value, 1, &len ) ) {
                    DBGPRINTF ( DBGERR, "fwrite() error\n" );
                };

                if ( q->virt_mzfbody_size == 0 ) {

                    if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( q->mzf_fp, 1 ) ) {
                        DBGPRINTF ( DBGERR, "fseek() error\n" );
                    };

                    unsigned int readlen;
                    uint8_t mzf_fname [ QDISK_MZF_FILENAME_LENGTH ];

                    FS_LAYER_FREAD ( q->mzf_fp, mzf_fname, sizeof ( mzf_fname ), &readlen );
                    if ( sizeof ( mzf_fname ) != readlen ) {
                        DBGPRINTF ( DBGERR, "fread() error\n" );
                    };

                    size_t i;
                    for ( i = 0; i < sizeof ( q->virt_saved_filename ) - 4; i++ ) {
                        if ( mzf_fname [ i ] < 0x20 ) break;
                        q->virt_saved_filename [ i ] = sharpmz_cnv_from ( mzf_fname [ i ] );
                    };
                    q->virt_saved_filename [ i ] = 0x00;
                    strcat ( q->virt_saved_filename, ".mzf" );

                    qdisk_virt_temp_finish ( );

                    q->virt_status = QDISK_VRTSTS_FREE_FILEAREA;
                };
            }
        };

    };
}


/**
 * @brief Čtení registru Z80 SIO mechaniky (data A, data B, řízení A, řízení B).
 *
 * Sdílené jádro qdisk_read_byte() (hlavní mechanika) a qdisk_aux_read_byte().
 * @param q Mechanika.
 * @param SIO_addr Adresa registru (bity 0 a 1 portu).
 * @return Hodnota na sběrnici.
 */
static uint8_t qd_sio_read ( st_QDISK *q, en_QDSIO_ADDR SIO_addr ) {


    uint8_t retval = 0x00;

    st_QDSIO_CHANNEL *channel = &q->channel[ SIO_addr & 0x01 ];

    /* stopa QDF: hlava doběhne do teď (vysílač: mezery, CRC, znaky
     * synchronizace; čtení: přejeté znaky) */
#ifdef COMPILE_FOR_EMULATOR
    qd_track_sync ( q );
    const unsigned track_pos0 = q->image_position;
#endif

    switch ( SIO_addr ) {

        case QDSIO_ADDR_CTRL_A:

            /* hunt phase */
            if ( ( channel->Wreg [ QDSIO_REGADDR_3 ] & 0x11 ) == 0x11 ) {

                channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x10;
                q->status &= ~QDSTS_IMG_SYNC;

                if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {

                    uint8_t sync1, sync2;

                    sync1 = qd_read_from_drive ( q );

                    int i;
                    for ( i = 0; i < 8; i++ ) {

                        sync2 = qd_read_from_drive ( q );

                        if ( ( sync1 == channel->Wreg [ QDSIO_REGADDR_6 ] ) && ( sync2 == channel->Wreg [ QDSIO_REGADDR_7 ] ) ) {
                            channel->Rreg [ QDSIO_REGADDR_0 ] &= 0xef; // inverze huntphase bitu a konec
                            q->status |= QDSTS_IMG_SYNC;
                            break;
                        }

                        sync1 = sync2;
                    };

                } else {

                    //printf ( "OK: hunt phase ( %d, %d)\n", q->virt_status, q->image_position );

                    if ( q->image_position == 0 ) {
                        /* automaticky predpokladame q->virt_status == QDISK_VRTSTS_MZFHEAD */

                        q->image_position = 3;
                        channel->Rreg [ QDSIO_REGADDR_0 ] &= 0xef; // inverze huntphase bitu a konec
                        q->status |= QDSTS_IMG_SYNC;

                    } else {

                        if ( q->virt_status != QDISK_VRTSTS_FREE_FILEAREA ) {

                            if ( q->virt_status == QDISK_VRTSTS_MZFHEAD ) {
                                qdisk_virt_prepare_mzf_body ( );
                                q->virt_status = QDISK_VRTSTS_MZFBODY;

                            } else {

                                if ( q->virt_status == QDISK_VRTSTS_QDHEADER ) {

                                    if ( ( q->image_position > 4 ) && ( q->virt_files_count != 0 ) ) {

                                        /* otevrit mzf a nastavit se na zacatek headeru */
                                        qdisk_virt_prepare_mzf_head ( );
                                        q->virt_status = QDISK_VRTSTS_MZFHEAD;

                                    } else {
                                        /* zadne soubory na disku nemame */
                                        q->virt_status = QDISK_VRTSTS_FREE_FILEAREA;
                                    };


                                } else if ( q->virt_status == QDISK_VRTSTS_MZFBODY ) {

                                    if ( ( q->virt_files_count - 1 ) > q->virt_file_num ) {

                                        /* otevrit dalsi mzf a nastavit se na zacatek headeru */
                                        q->virt_file_num++;
                                        qdisk_virt_prepare_mzf_head ( );
                                        q->virt_status = QDISK_VRTSTS_MZFHEAD;

                                    } else {
                                        /* zadne dalsi soubory na disku nemame */
                                        q->virt_status = QDISK_VRTSTS_FREE_FILEAREA;
                                    };
                                };
                            };

                            q->image_position = 3;
                            channel->Rreg [ QDSIO_REGADDR_0 ] &= 0xef; // inverze huntphase bitu a konec
                            q->status |= QDSTS_IMG_SYNC;

                        };
                    };
                };
            };

#ifdef COMPILE_FOR_EMULATOR
            /* stopa QDF: za synchronizací přijímač zahodí další znaky
             * synchronizace (WR3 bit 1 bez hunt) */
            if ( QD_IS_TRACK ( q ) && ( ( channel->Wreg [ QDSIO_REGADDR_3 ] & 0x13 ) == 0x03 )
                 && ( q->status & QDSTS_IMG_READY )
                 && ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) ) {
                qd_track_rx_skip_sync ( q );
            };
#endif

            channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x01; /* v prijimacim bufferu je alespon jeden bajt */
            channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x04; /* output buffer je prazdny */
#ifdef COMPILE_FOR_EMULATOR
            /* stopa QDF: buffer je volný až podle času (zápis rychlostí stopy) */
            if ( QD_IS_TRACK ( q ) && !qd_track_tx_ready ( q ) ) {
                channel->Rreg [ QDSIO_REGADDR_0 ] &= ~0x04;
            };
#endif

            if ( q->status & QDSTS_IMG_READY ) {
                channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x08; /* DCD 1: disk je pritomen */
            } else {
                channel->Rreg [ QDSIO_REGADDR_0 ] &= ~0x08;
            };

            if ( q->status & QDSTS_IMG_READONLY ) {
                channel->Rreg [ QDSIO_REGADDR_0 ] &= ~0x20; /* CTS 0: disk chranen proti zapisu */
            } else {
                channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x20;
            };

            /* pokud jsme prekrocili velikost media, tk zahlasime CRC error */
            if ( QD_MEDIUM_END ( q ) < q->image_position ) {
                channel->Rreg [ QDSIO_REGADDR_1 ] |= 0x40; /* CTS 1: CRC error */
            } else {
                channel->Rreg [ QDSIO_REGADDR_1 ] &= ~0x40;
            };
#ifdef COMPILE_FOR_EMULATOR
            /* stopa QDF: CRC přijatých znaků (kromě posledního) podle stopy */
            if ( QD_IS_TRACK ( q ) && q->tio.rx_have_last && ( q->tio.rx_crc != 0 ) ) {
                channel->Rreg [ QDSIO_REGADDR_1 ] |= 0x40;
            };
#endif

            retval = channel->Rreg [ channel->REG_addr & 0x03 ];

            //printf ( "%s(): channel: '%c', port: 0x%02x, retval: 0x%02x, (PC = 0x%04x)\n", __func__, channel->name, SIO_addr + 0xf4, retval, z80ex_get_reg ( g_mz800_main.cpu, regPC ) );

            break;

        case QDSIO_ADDR_CTRL_B:

            if ( q->status & QDSTS_HEAD_HOME ) {
                channel->Rreg [ QDSIO_REGADDR_0 ] = 0x08;
            } else {
                channel->Rreg [ QDSIO_REGADDR_0 ] = 0x00;
            };

            /* MZQ: konec bloku jako text "CRC" (stopa QDF vysílá skutečné CRC sama) */
            if ( !QD_IS_TRACK ( q ) && ( ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_5 ] & 0x1a ) == 0x0a ) ) {
                /* 0 = od resetu CRC se nic neodeslalo (viz st_QDISK::out_crc16) */
                if ( q->out_crc16 != 0 ) {
                    qd_write_into_drive ( q, 'C' );
                    qd_write_into_drive ( q, 'R' );
                    qd_write_into_drive ( q, 'C' );
                };
            };

            if ( QDSIO_REGADDR_0 == channel->REG_addr ) {
                retval = 0xff;
            } else {
                retval = channel->Rreg [ channel->REG_addr & 0x03 ];
            };

            break;

        case QDSIO_ADDR_DATA_A:

            q->status &= ~QDSTS_HEAD_HOME;

            if ( q->status & QDSTS_IMG_READY ) {
                retval = qd_read_from_drive ( q );
#ifdef COMPILE_FOR_EMULATOR
                if ( QD_IS_TRACK ( q ) ) qd_track_rx_byte ( q, retval );
#endif
            };
            break;

        case QDSIO_ADDR_DATA_B:
            retval = 0xff;
            break;
    };

    channel->REG_addr = QDSIO_REGADDR_0;

#ifdef COMPILE_FOR_EMULATOR
    /* stopa QDF: čtení (hunt, přeskočení synchronizace, data) posunulo hlavu */
    if ( QD_IS_TRACK ( q ) && ( q->image_position != track_pos0 ) ) qd_track_rx_consumed ( q );
#endif

    return retval;
}


/**
 * @brief Zápis do registru Z80 SIO mechaniky (data A, data B, řízení A, řízení B).
 *
 * Sdílené jádro qdisk_write_byte() (hlavní mechanika, záznam hwlog dělá obal)
 * a qdisk_aux_write_byte().
 * @param q Mechanika.
 * @param SIO_addr Adresa registru (bity 0 a 1 portu).
 * @param value Zapisovaná hodnota.
 */
static void qd_sio_write ( st_QDISK *q, en_QDSIO_ADDR SIO_addr, uint8_t value ) {

    st_QDSIO_CHANNEL *channel = &q->channel[ SIO_addr & 0x01 ];

    /* stopa QDF: hlava doběhne do teď ve stavu před zápisem */
#ifdef COMPILE_FOR_EMULATOR
    qd_track_sync ( q );
#endif


    /* zapis na CTRL [ A / B ] */
    if ( SIO_addr & 0x02 ) {

        channel->Wreg[ channel->REG_addr ] = value;

        if ( QDSIO_REGADDR_0 == channel->REG_addr ) {

            channel->REG_addr = value & 0x07;
            en_QDSIO_WR0CMD wr0cmd = ( value >> 3 ) & 0x07;

            /* reset vypoctu CRC odchozich dat */
            if ( ( value & 0xc0 ) == 0x80 ) {
                q->out_crc16 = 0;
#ifdef COMPILE_FOR_EMULATOR
                if ( channel->name == 'A' ) {
                    q->tio.tx_crc = 0;
                    q->tio.tx_crc_pending = 0;
                };
#endif
            };
#ifdef COMPILE_FOR_EMULATOR
            /* reset kontroly CRC prichozich dat (stopa QDF) */
            if ( ( ( value & 0xc0 ) == 0x40 ) && ( channel->name == 'A' ) ) {
                q->tio.rx_crc = 0;
                q->tio.rx_have_last = 0;
            };
#endif

            switch ( wr0cmd ) {

                case QDSIO_WR0CMD_RESET:
                    memset ( &channel->Wreg, 0x00, sizeof ( channel->Wreg ) );
                    break;

                case QDSIO_WR0CMD_NONE:
                case QDSIO_WR0CMD_RESET_INTF:
                case QDSIO_WR0CMD_SDLC_STOP:
                case QDSIO_WR0CMD_ENABLE_INT:
                case QDSIO_WR0CMD_RESET_OUTBUF_INT:
                case QDSIO_WR0CMD_RESET_ERRFL:
                case QDSIO_WR0CMD_RETI:
                    break;
            };

        } else {

            switch ( channel->REG_addr ) {


                case QDSIO_REGADDR_2:

                    /* nastaveni interrupt vectoru ( lze jen u kanalu B ) */
                    if ( channel->name == 'B' ) {
                        channel->Rreg [ channel->REG_addr ] = value;
                    }
                    break;

                    /* Rx CTRL*/
                case QDSIO_REGADDR_3:
                    if ( channel->Wreg [ QDSIO_REGADDR_3 ] & 0x10 ) {
                        /* vstup do rezimu Hunt */
                        channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x10;
                    };
                    break;

                    /* Tx CTRL */
                case QDSIO_REGADDR_5:

                    if ( channel->name == 'B' ) {

#ifdef COMPILE_FOR_EMULATOR
                        /* Karta Unicard s obrazem v této mechanice hlídá motor
                         * sama (výměna strany obrazu po vypnutí, unicard_qd_wr5b()). */
                        unicard_qd_wr5b ( ( q == &g_qdisk ) ? 0 : 1, value );
#endif

                        if ( ( channel->Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) == 0x00 ) {
                            /* QD motor nenaktivni */

                            if ( q->status & QDSTS_IMG_READY ) {

                                if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {

#ifdef COMPILE_FOR_EMULATOR
                                    /* Flush dirty RAM bufferu zpet do
                                     * souboru pri vypnuti motoru.
                                     * No-op kdyz handler ne-MEMORY, R/O,
                                     * nebo memspec.updated == 0. Konsolidace
                                     * pres verejne sync API (Faze 4). */
                                    qd_motor_off_sync ( q );
#else
                                    if ( FS_LAYER_FR_OK != FS_LAYER_FSEEK ( q->image_fp, 0 ) ) {
                                        DBGPRINTF ( DBGERR, "fseek() error\n" );
                                    };

                                    FS_LAYER_FSYNC ( q->image_fp );
#endif
                                };
                            };

                            qd_drive_reset ( q );

                        };

                    } else if ( QD_IS_TRACK ( q ) ) {
                        /* stopa QDF: BREAK a znaky synchronizace píše vysílač podle
                         * času (qd_track_tx_update() na konci obsluhy) */
                    } else {

                        if ( ( channel->Wreg[ QDSIO_REGADDR_5 ] & 0x18 ) == 0x18 ) {

                            /* signal preruseni vysilani + povoleno odesilani dat */

                            if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {
                                qd_write_into_drive ( q, 0x00 );
                            };

                        } else if ( ( channel->Wreg[ QDSIO_REGADDR_5 ] & 0x1a ) == 0x0a ) {
                            /* signal preruseni vysilani + povoleno odesilani dat + signal RTS */
                            /* zapis synchronizacni znacky */

                            if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {
                                qd_write_into_drive ( q, channel->Wreg[ QDSIO_REGADDR_6 ] );
                                qd_write_into_drive ( q, channel->Wreg[ QDSIO_REGADDR_7 ] );
                            } else {
                                //printf ( "WR SYNC: ( %d, %d)\n", q->virt_status, q->image_position );

                                if ( ( ( q->virt_status == QDISK_VRTSTS_QDHEADER ) && ( q->image_position == 0 ) ) || ( q->virt_status == QDISK_VRTSTS_FORMATING ) ) {

                                    q->image_position = 3;
                                } else {

                                    q->image_position = 3;

                                    if ( 0 != qd_disk_writeable ( q ) ) {

                                        if ( q->virt_status != QDISK_VRTSTS_WR_MZFHEAD ) {

                                            qdisk_virt_close_mzf ( );

                                            if ( qdisk_virt_temp_open ( cfgelement_get_text_value ( g_elm_virt_fp ) ) ) {
                                                memset ( q->virt_hdr, 0x00, sizeof ( q->virt_hdr ) );
                                                q->virt_status = QDISK_VRTSTS_WR_MZFHEAD;
                                            };

                                        } else {
                                            q->virt_status = QDISK_VRTSTS_WR_MZFBODY;

                                            /* hlavička MZF z přijaté hlavičky souboru QD, tělo za ní */
                                            qdisk_virt_store_header ( );
                                        };

                                    };

                                };
                            }
                        };

                    };
                    break;

                case QDSIO_REGADDR_0:
                case QDSIO_REGADDR_1:
                case QDSIO_REGADDR_4:
                case QDSIO_REGADDR_6:
                case QDSIO_REGADDR_7:
                    break;

            };

            channel->REG_addr = QDSIO_REGADDR_0;
        };

    } else {
        if ( channel->name == 'A' ) {
            /* součet je osmibitový; odeslaná data se součtem 0 se musí lišit od
             * stavu po resetu CRC, jinak by blok MZQ zůstal bez konce "CRC" */
            uint8_t sum = ( uint8_t ) ( q->out_crc16 ^ value );
            q->out_crc16 = sum ? sum : QDISK_OUT_SUM_ZERO;
#ifdef COMPILE_FOR_EMULATOR
            if ( QD_IS_TRACK ( q ) ) {
                qd_track_tx_data ( q, value );
            } else
#endif
            qd_write_into_drive ( q, value );
        };
    };

    /* stopa QDF: nový režim vysílače (WR5, motor, reset kanálu) */
#ifdef COMPILE_FOR_EMULATOR
    qd_track_tx_update ( q );
#endif
}



uint8_t qdisk_read_byte ( en_QDSIO_ADDR SIO_addr ) {
    return qd_sio_read ( &g_qdisk, SIO_addr );
}


void qdisk_write_byte ( en_QDSIO_ADDR SIO_addr, uint8_t value ) {

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* trace-suite hwlog: zaznamenat QD write (SIO).
     *
     * Payload:
     *   [0] = SIO_addr (0..3 = data A, data B, ctrl A, ctrl B)
     *   [1] = value
     *   [2..5] = rezervováno
     */
    if ( TEST_TRACE_HWLOG_DISPATCH ) {
        uint8_t payload[ 6 ] = {
            (uint8_t)( SIO_addr & 0xff ), value, 0, 0, 0, 0
        };
        hwlog_record ( HWLOG_CHIP_QD, HWLOG_QD_REGISTER_WRITE, payload );
    }
#endif
    qd_sio_write ( &g_qdisk, SIO_addr, value );
}


#ifdef COMPILE_FOR_EMULATOR
/* ------------------------------------------------------------------------
 * Druhá mechanika Quick Disk zapojená zařízením (qdisk.h, qdisk_aux_*)
 * ------------------------------------------------------------------------ */

void qdisk_aux_close ( void ) {
    st_QDISK *q = &s_qdisk_aux;
    if ( q->handler_valid ) {
        if ( ( q->handler.type != HANDLER_TYPE_MEMORY ) && q->handler.spec.filespec.fh ) fflush ( q->handler.spec.filespec.fh );
        generic_driver_close ( &q->handler );
    };
    fdc_fileid_clear ( &q->fileid );
    memset ( q, 0x00, sizeof ( *q ) );
    q->channel[0].name = 'A';
    q->channel[1].name = 'B';
    q->type = QDISK_TYPE_UNICARD;
    q->status = QDSTS_NO_DISC;
    qd_drive_reset ( q );
}


const char *qdisk_file_writer ( const st_FDC_FILEID *id ) {
    if ( !id || !id->path_key ) return NULL;
    if ( g_qdisk.handler_valid && g_qdisk.file_backed && !qdisk_own_readonly ( )
         && g_qdisk.storage_mode != QDISK_STORAGE_DISCARD && fdc_fileid_same ( &g_qdisk.fileid, id ) ) {
        return "the Quick Disk drive";
    };
    if ( s_qdisk_aux.handler_valid && s_qdisk_aux.storage_mode != QDISK_STORAGE_DISCARD
         && fdc_fileid_same ( &s_qdisk_aux.fileid, id ) ) {
        return "the second Quick Disk drive of the card";
    };
    return NULL;
}


int qdisk_aux_open ( const char *path ) {
    return qdisk_aux_open_ex ( path, 0 );
}


int qdisk_aux_open_ex ( const char *path, int discard ) {
    qdisk_aux_close ( );
    if ( ( path == NULL ) || ( path[0] == 0x00 ) ) return -1;

    st_QDISK *q = &s_qdisk_aux;
    st_DRIVER *driver;
    st_HANDLER *h;
    /* Jeden zapisovatel na soubor (E25 P2): soubor, do kterého už zapisuje
     * jiné médium, dostane druhá mechanika jen jako kopii v paměti
     * (DISCARD, do souboru nic). */
    st_FDC_FILEID wid;
    memset ( &wid, 0x00, sizeof ( wid ) );
    fdc_fileid_init ( &wid, path );
    if ( !discard ) {
        const char *who = mediafile_writer_find ( &wid, MEDIAFILE_SUBSYS_QDISK );
        if ( !who && g_qdisk.handler_valid && g_qdisk.file_backed && !qdisk_own_readonly ( )
             && g_qdisk.storage_mode != QDISK_STORAGE_DISCARD && fdc_fileid_same ( &g_qdisk.fileid, &wid ) ) {
            who = "the Quick Disk drive";
        };
        if ( who ) {
            fprintf ( stderr, "Quick Disk: image '%s' is written by %s; the second drive keeps changes in memory only\n",
                      path, who );
            discard = 1;
        };
    };
    if ( discard ) {
        driver = &g_memory_driver_static;
        h = generic_driver_open_memory_from_file ( &q->handler, driver, path );
    } else {
        driver = &g_file_driver;
        h = generic_driver_open_file ( &q->handler, driver, (char*) path, FILE_DRIVER_OPMODE_RW );
    };
    if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( q->handler.err != HANDLER_ERROR_NONE ) ) {
        fprintf ( stderr, "%s(%d): failed to open auxiliary QD image '%s': %s\n",
                  __FILE__, __LINE__, path, generic_driver_error_message ( &q->handler, driver ) );
        fdc_fileid_clear ( &wid );
        qdisk_aux_close ( );
        return -1;
    };

    q->fileid = wid;
    q->connected = QDISK_CONNECTED;
    q->handler_valid = 1;
    q->storage_mode = discard ? QDISK_STORAGE_DISCARD : QDISK_STORAGE_DIRECT;
    g_strlcpy ( q->filename, path, sizeof ( q->filename ) );
    q->status = QDSTS_IMG_READY | QDSTS_HEAD_HOME;
    /* QDF i ve druhé mechanice karty jako stopa (rozšíření emulátoru:
     * firmware karty QDF nezná, rozhodnutí 2026-12-14) */
    qd_track_setup ( q );
    return 0;
}


/**
 * @brief Mechanika karty: hlavní (g_qdisk) nebo druhá (s_qdisk_aux).
 * @param aux 0 = hlavní, jinak druhá.
 * @return Mechanika (nikdy NULL).
 */
static st_QDISK *qd_card_drive ( int aux ) {
    return aux ? &s_qdisk_aux : &g_qdisk;
}


uint8_t *qdisk_card_medium_copy ( int aux, uint32_t *size, uint32_t *pos ) {
    st_QDISK *q = qd_card_drive ( aux );
    if ( size ) *size = 0;
    if ( pos ) *pos = q->image_position;
    if ( !size || !q->handler_valid || !( q->status & QDSTS_IMG_READY ) ) return NULL;
    if ( q->handler.type == HANDLER_TYPE_MEMORY ) {
        st_HANDLER_MEMSPC *ms = &q->handler.spec.memspec;
        if ( !ms->ptr || ms->size == 0 || ms->size > G_MAXUINT32 ) return NULL;
        *size = (uint32_t) ms->size;
        return (uint8_t*) g_memdup2 ( ms->ptr, ms->size );
    };
    FILE *fh = q->handler.spec.filespec.fh;
    if ( !fh ) return NULL;
    fflush ( fh );
    if ( 0 != fseek ( fh, 0, SEEK_END ) ) return NULL;
    long len = ftell ( fh );
    if ( len <= 0 || (unsigned long) len > G_MAXUINT32 ) return NULL;
    uint8_t *data = g_malloc ( (gsize) len );
    if ( EXIT_SUCCESS != generic_driver_read ( &q->handler, 0, data, (uint32_t) len ) ) {
        g_free ( data );
        return NULL;
    };
    *size = (uint32_t) len;
    return data;
}


int qdisk_card_to_discard ( int aux ) {
    st_QDISK *q = qd_card_drive ( aux );
    if ( !q->handler_valid || !( q->status & QDSTS_IMG_READY ) ) return 0;
    if ( q->storage_mode == QDISK_STORAGE_DISCARD ) return 1;
    if ( q->handler.type == HANDLER_TYPE_MEMORY ) {
        /* CACHED: co se změnilo před přepnutím, patří do souboru */
        if ( !aux ) ( void ) qdisk_sync_drive ( );
        q->storage_mode = QDISK_STORAGE_DISCARD;
        return 1;
    };
    uint32_t size = 0;
    uint8_t *data = qdisk_card_medium_copy ( aux, &size, NULL );
    if ( !data ) return 0;
    generic_driver_close ( &q->handler );
    st_DRIVER *driver = &g_memory_driver_static;
    st_HANDLER *h = generic_driver_open_memory ( &q->handler, driver, size );
    if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( q->handler.err != HANDLER_ERROR_NONE ) ) {
        fprintf ( stderr, "%s(%d): cannot copy QD image '%s' into memory\n", __FILE__, __LINE__, q->filename );
        g_free ( data );
        q->handler_valid = 0;
        q->status = QDSTS_NO_DISC | QDSTS_HEAD_HOME;
        /* hlavní mechanika přišla o obraz: dřívější souhlas se zahozením neplatí */
        if ( !aux ) qd_note_medium_change ( );
        return 0;
    };
    memcpy ( q->handler.spec.memspec.ptr, data, size );
    g_free ( data );
    generic_driver_set_handler_readonly_status ( &q->handler, q->readonly );
    q->storage_mode = QDISK_STORAGE_DISCARD;
    return 1;
}


int qdisk_card_open_buffer ( int aux, const uint8_t *data, uint32_t size, const char *label ) {
    if ( !data || !size ) return 0;
    st_QDISK *q = qd_card_drive ( aux );
    /* stav mechaniky (SIO, hlava, synchronizace) patří mechanice, ne médiu */
    uint32_t pos = q->image_position;
    int bits = q->status & ( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC );
    uint16_t crc = q->out_crc16;
    /* stav stopy QDF také (u MZQ jsou pole nulová a nový běh začne teď) */
    st_QDISK_TRACK_IO tio = q->tio;
    if ( aux ) {
        st_QDISK_SIO_STATE st;
        qdisk_aux_sio_state_get ( &st );
        int had = qdisk_aux_is_ready ( );
        qdisk_aux_close ( );
        st_DRIVER *driver = &g_memory_driver_static;
        st_HANDLER *h = generic_driver_open_memory ( &q->handler, driver, size );
        if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( q->handler.err != HANDLER_ERROR_NONE ) ) {
            qdisk_aux_close ( );
            return 0;
        };
        memcpy ( q->handler.spec.memspec.ptr, data, size );
        q->connected = QDISK_CONNECTED;
        q->handler_valid = 1;
        q->storage_mode = QDISK_STORAGE_DISCARD;
        g_strlcpy ( q->filename, label ? label : "", sizeof ( q->filename ) );
        q->status = QDSTS_IMG_READY | QDSTS_HEAD_HOME;
        qd_track_setup ( q );
        if ( had ) {
            qdisk_aux_sio_state_set ( &st );
            q->tio = tio;
            qd_track_io_after_load ( q, 1 );
        };
        return 1;
    };
    if ( g_qdisk.connected != QDISK_CONNECTED ) return 0;
    qdisk_open_image_from_buffer_internal ( data, size, label ? label : "", 0, QDISK_STORAGE_DISCARD );
    if ( !( g_qdisk.status & QDSTS_IMG_READY ) ) return 0;
    g_qdisk.image_position = pos;
    g_qdisk.status = ( g_qdisk.status & ~( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC ) ) | bits;
    g_qdisk.out_crc16 = crc;
    g_qdisk.tio = tio;
    qd_track_io_after_load ( &g_qdisk, 1 );
    return 1;
}


int qdisk_aux_is_ready ( void ) {
    return ( s_qdisk_aux.handler_valid && ( s_qdisk_aux.status & QDSTS_IMG_READY ) ) ? 1 : 0;
}


const char *qdisk_aux_filename ( void ) {
    return qdisk_aux_is_ready ( ) ? s_qdisk_aux.filename : NULL;
}


uint8_t qdisk_aux_read_byte ( en_QDSIO_ADDR SIO_addr ) {
    return qd_sio_read ( &s_qdisk_aux, SIO_addr );
}


void qdisk_aux_write_byte ( en_QDSIO_ADDR SIO_addr, uint8_t value ) {
    qd_sio_write ( &s_qdisk_aux, SIO_addr, value );
}


void qdisk_aux_sio_state_get ( st_QDISK_SIO_STATE *st ) {
    const st_QDISK *q = &s_qdisk_aux;
    memset ( st, 0x00, sizeof ( *st ) );
    for ( int c = 0; c < 2; c++ ) {
        st->reg_addr[c] = (uint8_t) q->channel[c].REG_addr;
        memcpy ( st->wreg[c], q->channel[c].Wreg, sizeof ( st->wreg[c] ) );
        memcpy ( st->rreg[c], q->channel[c].Rreg, sizeof ( st->rreg[c] ) );
    };
    st->status = (uint8_t) q->status;
    st->image_position = (uint32_t) q->image_position;
    st->out_crc16 = q->out_crc16;
}


void qdisk_aux_sio_state_set ( const st_QDISK_SIO_STATE *st ) {
    st_QDISK *q = &s_qdisk_aux;
    if ( !q->handler_valid ) return;
    for ( int c = 0; c < 2; c++ ) {
        q->channel[c].REG_addr = (en_QDSIO_REGADRR) ( st->reg_addr[c] & 0x07 );
        memcpy ( q->channel[c].Wreg, st->wreg[c], sizeof ( st->wreg[c] ) );
        memcpy ( q->channel[c].Rreg, st->rreg[c], sizeof ( st->rreg[c] ) );
    };
    /* QDSTS_IMG_READY drží otevřený obraz, ne blok stavu */
    q->status = ( st->status & ( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC ) ) | QDSTS_IMG_READY;
    q->image_position = ( st->image_position > QDISK_IMAGE_MAX_SIZE + 1 ) ? QDISK_IMAGE_MAX_SIZE + 1 : st->image_position;
    q->out_crc16 = st->out_crc16;
    /* stav stopy QDF nese až qdisk_aux_track_io_set() (verze bloku karty
     * od E4b); do té doby vysílač a hlava začnou nový běh teď */
    qd_track_io_after_load ( q, 0 );
}


void qdisk_aux_track_io_get ( st_QDISK_TRACK_IO *t ) {
    *t = s_qdisk_aux.tio;
}


void qdisk_aux_track_io_set ( const st_QDISK_TRACK_IO *t ) {
    st_QDISK *q = &s_qdisk_aux;
    if ( !q->handler_valid ) return;
    if ( t ) q->tio = *t;
    qd_track_io_after_load ( q, t ? 1 : 0 );
}
#endif /* COMPILE_FOR_EMULATOR */


/**
 * @brief Odpojí zavaděč Unicard: mechanika zůstane prázdná typu IMAGE (MZ-1F11).
 *
 * Má účinek jen pro připojenou mechaniku typu UNICARD: zavře obraz
 * zavaděče a nastaví typ IMAGE, obraz MZ-1F11 neotevírá. Nastavení
 * (`mz1f11_std_filepath`, `mz1f11_write_protected`) se nemění: obraz
 * z nastavení otevře volající přes qdisk_open() (qdisk_apply_connection()
 * pro MZ-1F11, odpojení Unicardu v unicard_set_connected()), stejně jako
 * start s MZ-1F11 bez Unicardu. Přepnutí na virtuální QD (typ VIRTUAL
 * hned potom) tak obraz MZ-1F11 neotevře vůbec.
 *
 * Dřív (i 2.0.7) se tu volalo qdisk_open_image(""), které cestu
 * `mz1f11_std_filepath` v nastavení smazalo, takže přepnutí ze zavaděče
 * na MZ-1F11 nechalo mechaniku prázdnou i po restartu.
 *
 * @post Byla-li mechanika připojená typu UNICARD: typ IMAGE, žádný obraz
 *       (status QDSTS_NO_DISC | QDSTS_HEAD_HOME), nastavení beze změny.
 *       Jinak beze změny.
 * @pre Emu vlákno nebo zásah device_request (jako ostatní změny QD).
 */
void qdisk_deactivate_unicard_boot_loader ( void ) {
    if ( ( g_qdisk.connected == QDISK_CONNECTED ) && ( g_qdisk.type == QDISK_TYPE_UNICARD ) ) {
        /* Faze 5 (qdisk-rewrite): NEzapisovat do CFGELM mz1f11_write_protected.
         * Force R/O byl jen runtime přes qdisk_open_image_internal, user pref
         * (= mz1f11_write_protected v INI) zůstal po celou dobu UNICARD modu
         * netknutý. qdisk_open() pro IMAGE branch ho při reopen načte zpět
         * skrz standardní defaultní cestu (qdisk_open_image -> CFGELM read).
         * Totéž platí pro mz1f11_std_filepath: dřívější qdisk_open_image("")
         * ho mazalo, teď zůstane a obraz otevře volající (viz Doxygen). */
        qdisk_close ( );
        g_qdisk.type = QDISK_TYPE_IMAGE;
        g_qdisk.status = QDSTS_NO_DISC;
        qdisk_drive_reset ( );
        /* jako dřív konec qdisk_open() */
        g_qdisk.virt_saved_filename[0] = 0x00;    };
}


void qdisk_activate_unicard_boot_loader ( void ) {
    if ( g_qdisk.connected == QDISK_CONNECTED ) {
        qdisk_close ( );
    };
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_UNICARD;
    /* Faze 5 (qdisk-rewrite): NEvolat qdisk_set_write_protected(1) - to by
     * zapsalo do INI (mz1f11_write_protected=1) a přepsalo user pref pro IMAGE
     * mód. Force R/O řeší qdisk_open() UNICARD branch runtime přes
     * qdisk_open_image_internal(force_user_readonly=1). */
    qdisk_open ( );
}

int qdisc_get_write_protected(void)
{
    return cfgelement_get_bool_value ( g_elm_wrprt );
}


#ifdef COMPILE_FOR_EMULATOR
const char *qdisk_get_storage_mode_str ( void ) {
    if ( g_qdisk.external_profile.format != MZ_QD_IMAGE_FORMAT_UNKNOWN )
        return qdisk_storage_mode_to_string ( g_qdisk.storage_mode );
    /* Faze 3: CFGELM default je "cached", takze get_text_value nikdy nevrati
     * NULL pro existujici klic. Pro extra bezpecnost normalizujeme pres
     * parse + tostring (= fallback na "cached" pri neznamem stringu). */
    const char *raw = cfgelement_get_text_value ( g_elm_storage_mode );
    return qdisk_storage_mode_to_string ( qdisk_parse_storage_mode ( raw ) );
}


void qdisk_apply_storage_mode_switch ( const char *target_mode ) {
    /* Faze 3: zapis perzistentni volby + remount (pokud je co remountovat).
     * Volat z UI thread (nikdy z hot path Z80 emulace). */
    if ( target_mode == NULL ) return;

    /* Normalizujeme pres parser - zamezi ulozeni neznameho stringu do INI. */
    const char *normalized = qdisk_storage_mode_to_string ( qdisk_parse_storage_mode ( target_mode ) );
    cfgelement_set_text_value ( g_elm_storage_mode, (char*) normalized );

    /* Remount: jen pokud je drive aktualne mountnuty s image / unicard.
     * VIRTUAL rezim storage mode nepouziva - nedotykame se. */
    if ( ( g_qdisk.connected != QDISK_CONNECTED ) ) return;
    if ( ( g_qdisk.type != QDISK_TYPE_IMAGE ) && ( g_qdisk.type != QDISK_TYPE_UNICARD ) ) return;
    if ( ! ( g_qdisk.status & QDSTS_IMG_READY ) ) return;

    /* qdisk_close + qdisk_open: open precte aktualni filepath z CFGELM
     * (mz1f11_std_filepath pro IMAGE, unicard_get_mzfloader_image_filepath
     * pro UNICARD) a aplikuje novy storage_mode pres novou volbu driveru.
     *
     * POZN: existujici dirty RAM zmeny CACHED -> jiny mode by se ztratily
     * bez prompt. UI vrstva (menu_qdisk.cpp switch popup) detekuje tento
     * pripad pres qdisk_drive_has_ram_changes() a nabidne Save/Discard/Cancel
     * pred volanim teto funkce. Ochranu po přehrání záznamu nové otevření
     * zachová (qdisk_reopen()). */
    qdisk_reopen ( );
}


#ifdef COMPILE_FOR_EMULATOR
uint8_t *qdisk_copy_image ( size_t *size ) {
    if ( size ) *size = 0;
    if ( !size || !g_qdisk.handler_valid ) return NULL;
    if ( ( g_qdisk.type != QDISK_TYPE_IMAGE ) && ( g_qdisk.type != QDISK_TYPE_UNICARD ) ) return NULL;

    if ( g_qdisk.handler.type == HANDLER_TYPE_MEMORY ) {
        st_HANDLER_MEMSPC *ms = &g_qdisk.handler.spec.memspec;
        if ( !ms->ptr || ms->size == 0 ) return NULL;
        *size = ms->size;
        return (uint8_t *) g_memdup2 ( ms->ptr, ms->size );
    };

    /* DIRECT: obsah je v souboru - nejdřív flush. */
    if ( g_qdisk.handler.spec.filespec.fh ) fflush ( g_qdisk.handler.spec.filespec.fh );
    gchar *data = NULL;
    gsize len = 0;
    if ( !g_file_get_contents ( g_qdisk.filename, &data, &len, NULL ) || ( len == 0 ) ) {
        g_free ( data );
        return NULL;
    };
    *size = len;
    return (uint8_t *) data;
}


void qdisk_umount_keep_cfg ( void ) {
    /* obraz nasazený u odpojené mechaniky qdisk_close() nezavře: generace níž */
    const int had_medium = ( g_qdisk.handler_valid || ( g_qdisk.status & QDSTS_IMG_READY ) || g_qdisk.filename[0] ) ? 1 : 0;
    qdisk_close ( );
    /* qdisk_close() pracuje jen s připojenou mechanikou; obraz nasazený
     * přes qdisk_mount_image_buffer() u odpojené zavřít tady. */
    if ( g_qdisk.handler_valid ) {
        ( void ) qdisk_sync_drive ( );
        generic_driver_close ( &g_qdisk.handler );
        g_qdisk.handler_valid = 0;
    };
    qdisk_image_origin_clear ( );
    g_qdisk.filename[0] = 0x00;
    g_qdisk.user_readonly = 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.shared_readonly = 0;
    g_qdisk.replay_protect = 0;
    g_qdisk.readonly = 0;
    g_qdisk.storage_mode = QDISK_STORAGE_CACHED;
    g_qdisk.status = QDSTS_NO_DISC;
    if ( had_medium ) qd_note_medium_change ( );
}


int qdisk_mount_image_buffer ( const uint8_t *data, uint32_t size, int readonly, const char *label ) {
    qdisk_umount_keep_cfg ( );
    if ( ( data == NULL ) || ( size == 0 ) ) return EXIT_FAILURE;

    st_DRIVER *driver = &g_memory_driver_static;
    st_HANDLER *h = generic_driver_open_memory ( &g_qdisk.handler, driver, size );
    if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( g_qdisk.handler.err != HANDLER_ERROR_NONE ) ) {
        fprintf ( stderr, "%s(%d): cannot allocate QD image '%s' (%u B)\n", __FILE__, __LINE__,
                  label ? label : "", size );
        return EXIT_FAILURE;
    };
    memcpy ( g_qdisk.handler.spec.memspec.ptr, data, size );
    g_qdisk.handler_valid = 1;
    g_qdisk.replay_image = 1;
    /* starší záznamy nesou proud MZQ převedený při vložení, novější soubor QDF */
    qd_track_setup ( &g_qdisk );

    g_strlcpy ( g_qdisk.filename, label ? label : "replay", sizeof ( g_qdisk.filename ) );
    g_qdisk.storage_mode = QDISK_STORAGE_DISCARD;
    g_qdisk.user_readonly = readonly ? 1 : 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.readonly = g_qdisk.user_readonly;
    generic_driver_set_handler_readonly_status ( &g_qdisk.handler, g_qdisk.readonly );
    g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | ( g_qdisk.readonly ? QDSTS_IMG_READONLY : 0 );
    /* nové vložení z paměti (replay): dřívější souhlas se zahozením neplatí */
    qd_note_medium_change ( );
    return EXIT_SUCCESS;
}
#endif /* COMPILE_FOR_EMULATOR */


int qdisk_drive_has_ram_changes ( void ) {
    if ( ! g_qdisk.handler_valid ) return 0;
    if ( g_qdisk.handler.type != HANDLER_TYPE_MEMORY ) return 0;
    return g_qdisk.handler.spec.memspec.updated ? 1 : 0;
}


int qdisk_drive_has_unsaved_changes ( void ) {
    /* Faze 4: stejna sada guardu jako qdisk_flush_image_to_file() - vrati 1
     * pouze pokud by skutecny flush sahl na disk. CFG default zachova drive
     * neoznaceny dirty, dokud opravdu neproblehne zapis pres
     * generic_driver_write (memory_driver pak nastavi memspec.updated = 1). */
    if ( ! g_qdisk.handler_valid )                              return 0;
    if ( g_qdisk.handler.type != HANDLER_TYPE_MEMORY )          return 0;
    if ( g_qdisk.storage_mode != QDISK_STORAGE_CACHED )         return 0;
    if ( g_qdisk.status & QDSTS_IMG_READONLY )                  return 0;
    if ( g_qdisk.filename[0] == 0x00 )                          return 0;
    return g_qdisk.handler.spec.memspec.updated ? 1 : 0;
}


/**
 * @brief Pojistka: smí se kopie obrazu z paměti zapsat do souboru `filename`?
 *
 * Obraz se neuloží do jiného souboru, než ze kterého byl načten. Pole
 * `filename` totiž nemusí označovat soubor, jehož obsah mechanika drží:
 * načtení snapshotu záznamu vstupů ho přepisuje jménem ze snapshotu a obraz
 * znovu nevkládá (snap_qdisk.c; běžné načtení snapshotu vložené médium
 * nemění, pojistka je druhá obrana). Zápis celé kopie do takového souboru
 * by přepsal cizí obraz.
 *
 * Porovnává identitu souboru `filename` zjištěnou teď (fdc_fileid_init():
 * jedno otevření souboru) s identitou uloženou při vložení (`fileid`):
 *  - shoda (stejný klíč cesty, nebo stejné číslo souboru) = zápis povolen;
 *  - cílový soubor neexistuje nebo nejde zjistit jeho číslo: rozhoduje
 *    jen klíč cesty. Stejná cesta = zápis povolen (soubor smazaný za běhu
 *    se uložením obnoví jako dřív), jiná cesta = zápis odmítnut;
 *  - obraz, který ze souboru nepochází (`file_backed == 0`: přehrání
 *    vstupů, náhradní obraz zavaděče Unicard), žádný soubor nedrží a
 *    `filename` je jen jmenovka = zápis odmítnut.
 *
 * Odmítnutí kvůli jinému souboru ohlásí uživateli (baseui_show_message_tr():
 * okno se zprávou a stderr; fronta zpráv shodné zprávy po sobě slučuje;
 * při výslovném zahození, media_unsaved_discarding(), jen stderr),
 * odmítnutí u obrazu z paměti jen záznamem na stderr. Obojí zapíše jako
 * poslední selhání uložení (media_unsaved_note()).
 *
 * Co pojistka nepozná: soubor, který jiný program za běhu nahradil jiným
 * souborem téhož jména (klíč cesty se shoduje dál, fdc_fileid.h).
 *
 * @return 1 = zápis do `filename` je bezpečný, 0 = nezapisovat.
 * @pre Platný handler a neprázdné `filename`. Emu vlákno, pozastavená
 *      emulace nebo ukončování (qdisk_exit()).
 * @note Mění jen frontu zpráv a záznam selhání (media_unsaved.h); stav
 *       mechaniky ani příznak změn nemění.
 */
static int qdisk_save_target_ok ( void ) {
    if ( ! g_qdisk.file_backed ) {
        fprintf ( stderr, "qdisk: the image '%s' was not loaded from a file, not saved\n", g_qdisk.filename );
        media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, "the image was not loaded from a file" );
        return 0;
    };
    st_FDC_FILEID target;
    fdc_fileid_init ( &target, g_qdisk.filename );
    const int same = fdc_fileid_same ( &g_qdisk.fileid, &target ) ? 1 : 0;
    fdc_fileid_clear ( &target );
    if ( same ) return 1;
    media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename,
                         "the drive now refers to a different image file than the one it was loaded from" );
    /* výslovné zahození: uživatel o chybě ví, jen stderr (media_unsaved.h) */
    if ( media_unsaved_discarding ( ) ) {
        fprintf ( stderr, "qdisk: the Quick Disk was not saved: the drive refers to a different image file\n" );
    } else {
        baseui_show_message_tr ( 1, N_ ( "The Quick Disk was not saved: the drive now refers to a different image file than the one it was loaded from. Re-insert the image to continue." ) );
    };
    return 0;
}


/**
 * @brief Interní: bezpečně uloží kopii obrazu v paměti do jeho souboru.
 *
 * Společná operace synchronizace (qdisk_sync_drive()) i výslovného uložení
 * (qdisk_drive_force_save_to_file()): generic_driver_save_memory_safe()
 * zapíše nejdřív úplnou obnovovací kopii vedle originálu (když tam nejde,
 * do `<adresář profilu>/rescue`, media_unsaved_rescue_dir()) a pak přepíše
 * originál bez počátečního zkrácení. Originál smazaný za běhu vytvoří znovu
 * jako nový soubor (GENERIC_DRIVER_SAVE_CREATE_MISSING; soubor, který
 * mezitím vznikl jinak, nepřepíše), jak to slibuje qdisk_save_target_ok().
 *
 * Soubor, který od vložení nebo posledního uložení změnil jiný program
 * (`fileprint`), se nepřepíše, dokud to uživatel nepotvrdí
 * (media_unsaved_overwrite_allowed()): vznikne jen úplná obnovovací kopie
 * a uložení skončí chybou s příznakem media_unsaved_note_file_changed().
 *
 * Kontroly, zda se smí zapisovat (režim, ochrana, vlastnictví souboru,
 * cílový soubor, karta Unicard), dělá volající.
 *
 * Úspěch: `memspec.updated` = 0 a kopie je smazaná. Selhání: `updated`
 * zůstává, řádek na stderr a media_unsaved_note() s fází, chybou a cestou
 * k úplné kopii, pokud zůstala (selhal přepis originálu; originál může být
 * neúplný). Selhání kopie originál nezměnilo; zůstala-li úplná kopie
 * z dřívějšího neúspěšného uložení, hlášení uvede i ji (nese starší stav).
 * Selhala-li i náhradní kopie, hlášení uvede i její chybu.
 *
 * @param what Popis operace pro stderr (anglicky, "flush", "force-save").
 * @return 1 = obraz je celý v souboru, 0 = selhání.
 * @pre Platný paměťový handler a neprázdné `filename`; emu vlákno,
 *      pozastavená emulace nebo ukončování; cíl prošel qdisk_save_target_ok().
 * @post `g_qdisk.rescue` popisuje výsledek (qdisk_rescue_path()).
 */
static int qdisk_save_image ( const char *what ) {
    st_HANDLER output = g_qdisk.handler;
    uint8_t *encoded = NULL;
    if ( g_qdisk.external_profile.format != MZ_QD_IMAGE_FORMAT_UNKNOWN ) {
        size_t encoded_size = 0;
        const mz_qd_image_error_t error = qdisk_encode_external (
            output.spec.memspec.ptr, output.spec.memspec.size, &encoded, &encoded_size );
        if ( error != MZ_QD_IMAGE_OK ) {
            const char *reason = mz_qd_image_error_string ( error );
            fprintf ( stderr, "Can't save QD image '%s': %s\n", g_qdisk.filename, reason );
            media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, "%s", reason );
            return 0;
        }
        output.spec.memspec.ptr = encoded;
        output.spec.memspec.size = (uint32_t)encoded_size;
    }
    char *fallback = media_unsaved_rescue_dir ( );
    const int changed = ( ! media_unsaved_overwrite_allowed ( MEDIA_UNSAVED_KIND_QD, 0 )
                          && fdc_fileprint_file_changed ( &g_qdisk.fileprint, g_qdisk.filename ) ) ? 1 : 0;
    /* cíl prošel qdisk_save_target_ok(): soubor smazaný za běhu se smí znovu vytvořit */
    const int saved = generic_driver_save_memory_safe ( &output, g_qdisk.filename, fallback,
                                                          changed ? GENERIC_DRIVER_SAVE_RESCUE_ONLY :
                                                          GENERIC_DRIVER_SAVE_CREATE_MISSING |
                                                              ( encoded ? GENERIC_DRIVER_SAVE_ATOMIC_REPLACE : 0 ),
                                                          &g_qdisk.rescue );
    if ( saved == EXIT_SUCCESS ) {
        fdc_fileprint_data ( &g_qdisk.fileprint, output.spec.memspec.ptr, output.spec.memspec.size );
        if ( encoded ) {
            fdc_fileid_clear ( &g_qdisk.fileid );
            fdc_fileid_init ( &g_qdisk.fileid, g_qdisk.filename );
            memcpy ( g_qdisk.external_container, encoded, output.spec.memspec.size );
        }
    }
    free ( encoded );
    if ( saved == EXIT_SUCCESS ) {
        g_free ( fallback );
        g_qdisk.handler.spec.memspec.updated = 0;
        /* z paměti, ne ze souboru: zápis jiného programu hned po uložení se tak pozná */
        return 1;
    };
    if ( changed ) {
        g_free ( fallback );
        char *note = media_unsaved_changed_reason ( &g_qdisk.rescue );
        fprintf ( stderr, "qdisk: failed to %s QD image '%s': %s\n", what, g_qdisk.filename, note );
        media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, "%s", note );
        media_unsaved_note_file_changed ( );
        g_free ( note );
        return 0;
    };
    /* rozepsaný originál je naše práce, ne změna jiného programu: opakování ho smí přepsat */
    if ( g_qdisk.rescue.fail_phase > GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN ) fdc_fileprint_file ( &g_qdisk.fileprint, g_qdisk.filename );
    const int err = g_qdisk.rescue.fail_errno;
    const char *phase = generic_driver_save_phase_name ( g_qdisk.rescue.fail_phase );
    const char *rescue = generic_driver_rescue_path ( &g_qdisk.rescue );
    const int orig_touched = ( g_qdisk.rescue.fail_phase >= GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN ) ? 1 : 0;
    /* selhala i kopie v náhradním adresáři: dopsat do hlášení */
    char *fb_note = ( g_qdisk.rescue.fallback_phase != GENERIC_DRIVER_SAVE_PHASE_NONE )
        ? g_strdup_printf ( "; a rescue copy in '%s' failed too (%s: %s)", fallback ? fallback : "",
                            generic_driver_save_phase_name ( g_qdisk.rescue.fallback_phase ),
                            g_strerror ( g_qdisk.rescue.fallback_errno ) )
        : g_strdup ( "" );
    if ( rescue && ! orig_touched ) {
        /* nová kopie selhala, originál tento pokus nezměnil; starší úplná
         * kopie z dřívějšího neúspěšného uložení zůstala */
        fprintf ( stderr, "qdisk: failed to %s QD image '%s' (%s: %s%s); this attempt did not change the file, "
                          "a rescue copy from an earlier failed save is in '%s'\n",
                  what, g_qdisk.filename, phase, g_strerror ( err ), fb_note, rescue );
        media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename,
                             "can't write the file: %s (%s%s); a rescue copy from an earlier failed save is in '%s'",
                             g_strerror ( err ), phase, fb_note, rescue );
    } else if ( rescue ) {
        /* originál se neotevřel = beze změny; jinak může být neúplný */
        const char *state = ( g_qdisk.rescue.fail_phase == GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN )
                            ? "this attempt did not change the file" : "the file may be incomplete";
        fprintf ( stderr, "qdisk: failed to %s QD image '%s' (%s: %s); %s, "
                          "a complete copy of the image is in '%s'\n",
                  what, g_qdisk.filename, phase, g_strerror ( err ), state, rescue );
        media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename,
                             "can't write the file (%s: %s); %s, a complete copy of the image is in '%s'",
                             phase, g_strerror ( err ), state, rescue );
    } else {
        fprintf ( stderr, "qdisk: failed to %s QD image '%s' (%s: %s%s); the file is unchanged\n",
                  what, g_qdisk.filename, phase, g_strerror ( err ), fb_note );
        media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename,
                             "can't write the file: %s (%s%s)", g_strerror ( err ), phase, fb_note );
    };
    g_free ( fb_note );
    g_free ( fallback );
    return 0;
}


const char *qdisk_rescue_path ( void ) {
    return generic_driver_rescue_path ( &g_qdisk.rescue );
}


int qdisk_sync_drive ( void ) {
    /* Faze 4: verejny equivalent qdisk_flush_image_to_file(). Pouziva stejnou
     * guard logiku pres qdisk_drive_has_unsaved_changes(), takze no-op pripady
     * (DISCARD, R/O, no handler, no dirty) projdou jako uspech bez
     * zapisu. Po flushi vynuluje memspec.updated. */
    if ( g_qdisk.handler_valid && ( g_qdisk.handler.type == HANDLER_TYPE_FILE ) ) {
        /* DIRECT (E28 N23): zápisy programu leží ve vyrovnávací paměti
         * stdio; předání souboru (ochrana, přepnutí režimu, převzetí jiným
         * médiem) je musí mít fyzicky v souboru. */
        if ( EXIT_SUCCESS != generic_driver_flush_file ( &g_qdisk.handler ) ) {
            const int err = errno;
            fprintf ( stderr, "%s(%d): qdisk_sync_drive: failed to flush QD image '%s' to file: %s\n",
                      __FILE__, __LINE__, g_qdisk.filename, strerror ( err ) );
            media_unsaved_note ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename, "can't write the file: %s", g_strerror ( err ) );
            return 0;
        };
        return 1;
    };
    if ( ! qdisk_drive_has_unsaved_changes ( ) ) return 1;
    if ( ! qdisk_save_target_ok ( ) ) return 0; /* jiný soubor, než ze kterého byl obraz načten */

    return qdisk_save_image ( "flush" );
}


int qdisk_save_before_release ( void ) {
    if ( ! g_qdisk.handler_valid ) return 1;
    /* v témže zásahu už zahozené: znovu neukládat (media_unsaved.h) */
    if ( media_unsaved_discarded ( MEDIA_UNSAVED_KIND_QD, 0 ) ) return 1;
    if ( qdisk_sync_drive ( ) ) return 1;
    if ( ! media_unsaved_discard_failed ( MEDIA_UNSAVED_KIND_QD, 0, g_qdisk.filename ) ) return 0;
    /* Výslovné zahození: zavření (qdisk_close()) kopii už neukládá. Příznak
     * se vrátí, když zásah nakonec neproběhne a obraz zůstane
     * (media_unsaved_discard_clear_updated()). DIRECT nemá co zahodit;
     * vyrovnávací paměť stdio zkusí zapsat fclose(). */
    if ( g_qdisk.handler.type == HANDLER_TYPE_MEMORY )
        media_unsaved_discard_clear_updated ( MEDIA_UNSAVED_KIND_QD, 0, &g_qdisk.handler.spec.memspec.updated );
    return 1;
}


int qdisk_check_replace ( const char *new_path ) {
    if ( ! g_qdisk.handler_valid || ! new_path || ! new_path[0] ) return 0;
    /* neexistující soubor vložení vytvoří (qdisk_mount_path()); jinak stejné
     * otevření jako vložení (generic_driver_open_*(): g_fopen()) */
    if ( QDISK_ACCESS ( new_path, F_OK ) == -1 ) return 0;
    const char *reason = NULL;
    const int qdf = qdisk_qdf_probe ( new_path, &reason );
    if ( qdf ) return qdf > 0 ? 0 : -1;
    if ( qdisk_path_is_external ( new_path ) ) {
        gchar *container = NULL;
        gsize container_size = 0;
        uint8_t *logical = NULL;
        size_t logical_size = 0;
        mz_qd_image_profile_t profile;
        const mz_qd_image_error_t result = qdisk_read_external ( new_path, &container, &container_size,
                                                                 &logical, &logical_size, &profile );
        g_free ( container );
        free ( logical );
        return result == MZ_QD_IMAGE_OK ? 0 : -1;
    }
    /* adresář zvlášť: v Linuxu ho fopen() pro čtení otevře (EISDIR vrátí až čtení) */
    FILE *fh = NULL;
    if ( g_file_test ( new_path, G_FILE_TEST_IS_DIR ) )
        errno = EISDIR;
    else
        fh = g_fopen ( new_path, "rb" );
    if ( ! fh ) {
        fprintf ( stderr, "qdisk: the image '%s' cannot be opened (%s), the Quick Disk keeps its image\n",
                  new_path, g_strerror ( errno ) );
        return -1;
    };
    fclose ( fh );
    return 0;
}


int qdisk_drive_force_save_to_file ( void ) {
    /* Faze 4: bypass storage_mode gate - pro "Save and switch" akci ve
     * storage switch popupu, kde user explicitne chce zapsat RAM buffer
     * i kdyz je aktualne DISCARD mode. Ostatni guards (handler valid,
     * MEMORY type, !R/O, filename non-empty) zustavaji - bez nich nelze
     * fyzicky zapsat. */
    if ( ! g_qdisk.handler_valid )                              return 0;
    if ( g_qdisk.handler.type != HANDLER_TYPE_MEMORY )          return 0;
    if ( g_qdisk.status & QDSTS_IMG_READONLY )                  return 0;
    if ( g_qdisk.filename[0] == 0x00 )                          return 0;
    /* Mechanika karty Unicard kopii v paměti nikdy neukládá (E26b R1): obraz
     * zapisuje přímo (DIRECT), kopii má jen s Read-only SD (DISCARD,
     * unicard_card_qd_discard()) a ta se na SD nesmí dostat ani na výslovný
     * pokyn (invariant 2). Platí i po vypnutí Read-only SD: přepnutí do
     * DISCARD je jednosměrné (qdisk_card_to_discard()). Kopii CACHED má
     * karta jen u zavaděče (jen pro čtení; E26c S6, QDF od E4b qd-lib karta
     * zapisuje jako MZQ), ten odmítla už kontrola ochrany výš. */
    if ( QDISK_TEST_TYPE_UNICARD && g_qdisk.file_backed ) {
        fprintf ( stderr, "Quick Disk: the image '%s' belongs to the Unicard card, not saved\n", g_qdisk.filename );
        baseui_show_message_tr ( 1, N_ ( "The image was not saved: the Unicard card holds it without writing it back (read-only SD card)." ) );
        return 0;
    };
    if ( ! qdisk_save_target_ok ( ) )                           return 0; /* jiný soubor, než ze kterého byl obraz načten */
    /* Soubor zapisuje jiné médium (FDD, RAM disk, druhá mechanika karty;
     * E26 N15): kopie v paměti je starší než jeho zápisy, uložení by je
     * přepsalo. */
    const char *who = qdisk_other_writer ( );
    if ( who ) {
        fprintf ( stderr, "Quick Disk: the image '%s' is written by %s, not saved\n", g_qdisk.filename, who );
        baseui_show_message_tr ( 1, N_ ( "The image was not saved: another medium writes to its file." ) );
        return 0;
    };

    return qdisk_save_image ( "force-save" );
}
#endif
