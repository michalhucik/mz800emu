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
#include "qdisk_qdf.h"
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
 * @post `file_backed` = 0, `replay_image` = 0, `fileid` je prázdná,
 *       `rescue` je nulová.
 */
static void qdisk_image_origin_clear ( void ) {
    g_qdisk.file_backed = 0;
    g_qdisk.replay_image = 0;
    fdc_fileid_clear ( &g_qdisk.fileid );
    if ( generic_driver_rescue_path ( &g_qdisk.rescue ) ) {
        fprintf ( stderr, "qdisk: the complete copy of the Quick Disk image from the last failed save stays in '%s'\n",
                  generic_driver_rescue_path ( &g_qdisk.rescue ) );
    };
    generic_driver_rescue_forget ( &g_qdisk.rescue );
}
#endif


uint8_t qdisk_virt_scan_directory ( void ) {

    char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );

    if ( strlen ( dirpath ) == 0 ) {
        return 0x00;
    };

    FS_LAYER_DIR_HANDLE *dh = NULL;
    FS_LAYER_DIR_ITEM *ditem;
    unsigned mzf_files_count = 0;


    dh = FS_LAYER_DIR_OPEN ( dirpath );
    if ( dh == NULL ) {
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't open dir '%s': %s", dirpath, FS_LAYER_GET_ERROR_MESSAGE ( ) );
#endif
        return 0x00;
    };

    while ( ( ditem = FS_LAYER_DIR_READ ( dh ) ) != NULL ) {
        if ( FS_LAYER_DITEM_IS_FILE ( dirpath, ditem ) ) {

            const char *fname = FS_LAYER_DITEM_GET_NAME ( ditem );
            unsigned len = strlen ( fname );

            if ( len > 4 ) {
                if ( 0 == strcasecmp ( &fname [ len - 4 ], ".mzf" ) ) {
                    //printf ( "QDISK VIRT FOUND: %d. [%s]\n", mzf_files_count, fname );
                    mzf_files_count++;
                    if ( mzf_files_count == 127 ) break; /* max pocet souboru (254 bloku) */
                };
            };
        };
    };
    FS_LAYER_DIR_CLOSE ( dh );

    return mzf_files_count;
}


void qdisk_virt_close_mzf ( ) {
    if ( g_qdisk.mzf_fp != NULL ) {
        FS_LAYER_FSYNC ( g_qdisk.mzf_fp );
        FS_LAYER_FCLOSE ( g_qdisk.mzf_fp );
        g_qdisk.mzf_fp = NULL;
    };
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


void qdisk_virt_prepare_mzf_head ( void ) {

    qdisk_virt_close_mzf ( );

    char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );

    FS_LAYER_DIR_HANDLE *dh = NULL;
    FS_LAYER_DIR_ITEM *ditem;
    unsigned mzf_files_count = 0;

    dh = FS_LAYER_DIR_OPEN ( dirpath );
    if ( dh == NULL ) {
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't open dir '%s': %s", dirpath, FS_LAYER_GET_ERROR_MESSAGE ( ) );
#endif
        return;
    };

    while ( ( ditem = FS_LAYER_DIR_READ ( dh ) ) != NULL ) {
        if ( FS_LAYER_DITEM_IS_FILE ( dirpath, ditem ) ) {

            const char *fname = FS_LAYER_DITEM_GET_NAME ( ditem );
            unsigned len = strlen ( fname );

            if ( 0 == strcasecmp ( &fname [ len - 4 ], ".mzf" ) ) {

                if ( g_qdisk.virt_saved_filename[0] == 0x00 ) {

                    if ( mzf_files_count == g_qdisk.virt_file_num ) {
                        qdisk_virt_open_mzf_for_read ( (const char*) dirpath, FS_LAYER_DITEM_GET_NAME ( ditem ) );
                        break;
                    };

                } else if ( mzf_files_count == ( g_qdisk.virt_files_count - 1 ) ) {
                    /* po tom co jsme zapsali soubor, provadime kontrolu ctenim - zapsany soubor tedy potrebujeme cist jako posledni */
                    qdisk_virt_open_mzf_for_read ( (const char*) dirpath, g_qdisk.virt_saved_filename );
                    break;

                } else if ( mzf_files_count == g_qdisk.virt_file_num ) {
                    qdisk_virt_open_mzf_for_read ( (const char*) dirpath, FS_LAYER_DITEM_GET_NAME ( ditem ) );
                    break;
                };

                mzf_files_count++;
                if ( mzf_files_count == 127 ) break; /* max pocet souboru (254 bloku) */
            };
        };
    };
    FS_LAYER_DIR_CLOSE ( dh );

    if ( g_qdisk.mzf_fp == NULL ) {
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't prepare MZF file num '%d'", g_qdisk.virt_file_num );
#endif        
    }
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

#define QDISK_CREATE_BLOCK_SIZE 100


void qdisk_create_image ( char *filename ) {

    FILE *fp;

    printf ( "\nQuick Disk: create new QD image '%s'\n", filename );

    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( fp, filename, FS_LAYER_FMODE_W ) ) {
        DBGPRINTF ( DBGERR, "fopen()\n" );
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't create file '%s': %s", filename, strerror ( errno ) );
#endif
        return;
    };

    uint8_t block [ QDISK_CREATE_BLOCK_SIZE ];
    memset ( &block, 0x00, sizeof ( block ) );

    unsigned i;
    unsigned len;

    for ( i = QDISK_FORMAT_SIZE; i >= QDISK_CREATE_BLOCK_SIZE; i -= QDISK_CREATE_BLOCK_SIZE ) {
        if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( fp, &block, sizeof ( block ), &len ) ) {
            DBGPRINTF ( DBGERR, "fwrite() error\n" );
        };
    };

    if ( i ) {
        if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( fp, &block, i, &len ) ) {
            DBGPRINTF ( DBGERR, "fwrite() error\n" );
        };
    };

    if ( FS_LAYER_FR_OK != FS_LAYER_FSYNC ( fp ) ) {
        DBGPRINTF ( DBGERR, "fsync()\n" );
#ifdef COMPILE_FOR_EMULATOR
        baseui_error ( "Can't sync file '%s': %s", filename, strerror ( errno ) );
#endif        
    };

    FS_LAYER_FCLOSE ( fp );
}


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
 * @brief Pozná obraz QDF a převede ho na proud bajtů ve tvaru MZQ (qdisk_qdf.h).
 *
 * Přečte prvních QDISK_QDF_HEADER_SIZE bajtů souboru; nezačínají-li textem
 * `-QD format-`, vrátí 0 a nic nealokuje. Jinak zkontroluje velikost
 * souboru (nejvýš qdisk_qdf_max_file_size(QDISK_FORMAT_SIZE), zdůvodnění
 * u QDISK_QDF_MAX_STREAM_FACTOR v qdisk_qdf.h; větší soubor se vůbec
 * nenačte), načte celý soubor, převede ho (doplnění nulami na
 * QDISK_FORMAT_SIZE) a výsledek vrátí v nově alokovaném bufferu. Bloky
 * s vadným CRC se převedou také; jejich počet a první z nich, stejně jako
 * vynechaný useknutý blok, se vypíšou jako varování na stderr (anglicky,
 * stejně jako ostatní hlášení mechaniky).
 *
 * @param filepath Cesta k souboru v UTF-8.
 * @param out_stream Výstup: buffer s proudem (alokuje g_malloc(), uvolní
 *                   volající g_free()); při návratu 0 nebo -1 je NULL.
 * @param out_size Výstup: velikost proudu v bajtech (0 při návratu 0 a -1).
 * @param out_reason Výstup: při návratu -1 statický anglický text důvodu
 *                   (pro hlášení uživateli), jinak NULL.
 * @return 1 = obraz QDF převeden, 0 = soubor není QDF (nebo nejde otevřít -
 *         chybu pak ohlásí běžné otevření obrazu), -1 = hlavička QDF, ale
 *         soubor je příliš velký, nejde načíst nebo v něm není ani jeden blok.
 * @note Volat z vlákna, které vkládá médium (UI/lifecycle, ne horká cesta).
 */
static int qdisk_qdf_load_stream ( const char *filepath, uint8_t **out_stream, size_t *out_size,
                                   const char **out_reason ) {
    *out_stream = NULL;
    *out_size = 0;
    *out_reason = NULL;

    FILE *fp = NULL;
    if ( FS_LAYER_FR_OK != QDISK_FOPEN ( fp, filepath, FS_LAYER_FMODE_RO ) ) return 0;
    uint8_t head[QDISK_QDF_HEADER_SIZE];
    size_t got = fread ( head, 1, sizeof ( head ), fp );
    if ( !qdisk_qdf_is_qdf ( head, got ) ) {
        fclose ( fp );
        return 0;
    };
    /* Velikost před načtením celého souboru: ftell() vrací long, soubor nad
     * 2 GB (nebo chyba) dá -1 a odmítne se také. */
    long fsize = -1;
    if ( 0 == fseek ( fp, 0, SEEK_END ) ) fsize = ftell ( fp );
    fclose ( fp );
    size_t max_size = qdisk_qdf_max_file_size ( QDISK_FORMAT_SIZE );
    if ( ( fsize < 0 ) || ( (unsigned long) fsize > max_size ) ) {
        fprintf ( stderr, "qdisk: QDF image '%s' is too large (%ld B, at most %lu B)\n",
                  filepath, fsize, (unsigned long) max_size );
        *out_reason = "the file is too large for a Quick Disk image";
        return -1;
    };

    gchar *data = NULL;
    gsize len = 0;
    if ( !g_file_get_contents ( filepath, &data, &len, NULL ) ) {
        *out_reason = "the file can't be read";
        return -1;
    };
    if ( len > max_size ) {
        /* soubor mezitím narostl */
        g_free ( data );
        *out_reason = "the file is too large for a Quick Disk image";
        return -1;
    };

    st_QDISK_QDF_INFO info;
    size_t need = qdisk_qdf_to_stream ( (const uint8_t *) data, len, NULL, 0, QDISK_FORMAT_SIZE, &info );
    if ( ( need == 0 ) || ( info.blocks == 0 ) ) {
        fprintf ( stderr, "qdisk: QDF image '%s' contains no block\n", filepath );
        g_free ( data );
        *out_reason = "the image contains no block";
        return -1;
    };
    uint8_t *stream = (uint8_t *) g_malloc ( need );
    size_t n = qdisk_qdf_to_stream ( (const uint8_t *) data, len, stream, need, QDISK_FORMAT_SIZE, &info );
    g_free ( data );
    if ( n == 0 ) {
        g_free ( stream );
        *out_reason = "the image can't be converted";
        return -1;
    };

    if ( info.bad_crc ) {
        fprintf ( stderr, "qdisk: WARNING: QDF image '%s': %u of %u blocks have a bad CRC (first: block %u); converted anyway\n",
                  filepath, info.bad_crc, info.blocks, info.first_bad_block );
    };
    if ( info.truncated ) {
        fprintf ( stderr, "qdisk: WARNING: QDF image '%s': the last block runs past the end of the image and was skipped\n",
                  filepath );
    };
    fprintf ( stderr, "qdisk: QDF image '%s': %u blocks, mounted write protected\n", filepath, info.blocks );

    *out_stream = stream;
    *out_size = n;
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
 * @post g_qdisk.user_readonly == g_qdisk.fs_readonly == g_qdisk.shared_readonly == g_qdisk.readonly == 0,
 *       g_qdisk.storage_mode == QDISK_STORAGE_CACHED.
 */
static void qdisk_mount_state_clear ( void ) {
    g_qdisk.user_readonly = 0;
    g_qdisk.fs_readonly = 0;
    g_qdisk.shared_readonly = 0;
    g_qdisk.readonly = 0;
    g_qdisk.storage_mode = QDISK_STORAGE_CACHED;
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
 * @param filepath Cesta k souboru .mzq nebo .qdf. Prázdný string = vyčistit CFGELM
 *                 `mz1f11_std_filepath` a skončit. Obraz QDF (pozná se podle
 *                 hlavičky, ne podle přípony) se převede v paměti
 *                 (qdisk_qdf_load_stream()) a vloží vždy jako CACHED
 *                 a chráněný proti zápisu (fs_readonly = 1); do souboru
 *                 .qdf se nikdy nezapisuje. Když se obraz nevloží (chyba
 *                 QDF nebo otevření), vrátí se ochrana a režim uložení do
 *                 stavu bez obrazu (qdisk_mount_state_clear()).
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
static void qdisk_open_image_internal ( const char *filepath,
                                        int mode_override,
                                        int force_user_readonly,
                                        int suppress_cfg_write ) {

    if ( g_qdisk.connected == QDISK_CONNECTED ) {

        /* Dosavadní obraz se zavře (uloží) dřív, než se stav nastaví na
         * "bez disku": qdisk_close() pracuje jen s připraveným obrazem
         * a jinak by kopii neuložil a soubor nechal otevřený (E27 N21,
         * chyba i ve 2.0.7). */
        qdisk_close ( );
        g_qdisk.status = QDSTS_NO_DISC;

        qdisk_drive_reset ( );

        if ( strlen ( filepath ) != 0 ) {

            unsigned read_only_flag;
            int readonly_effective;

            /* Faze 2: 3-state R/O model.
             *   user_readonly = persistentni CFGELM (user pref) NEBO force
             *   fs_readonly   = runtime W_OK access check
             *   readonly      = user || fs (effective)
             * QDSTS_IMG_READONLY i handler.status R/O bit reflektuji effective. */
            if ( force_user_readonly >= 0 ) {
                g_qdisk.user_readonly = force_user_readonly ? 1 : 0;
            } else {
                g_qdisk.user_readonly = cfgelement_get_bool_value ( g_elm_wrprt ) ? 1 : 0;
            };
            /* --qd-readonly (qdisk_cli.h) chrání mechaniku jen pro tento běh,
             * do INI se nezapisuje (jako --fdd-readonly) */
            if ( qdisk_cli_readonly ( ) ) g_qdisk.user_readonly = 1;

            /* Obraz QDF: převést v paměti na proud MZQ (qdisk_qdf.h). Zápis
             * zpět do QDF emulátor neumí, obraz je proto vždy chráněný proti
             * zápisu: fs_readonly = 1 (soubor nejde zapisovat ve svém
             * formátu; okno a menu Quick Disku to ukážou jako [FS R/O]). */
            uint8_t *qdf_stream = NULL;
            size_t qdf_stream_size = 0;
            const char *qdf_reason = NULL;
            int qdf = qdisk_qdf_load_stream ( filepath, &qdf_stream, &qdf_stream_size, &qdf_reason );

            g_qdisk.fs_readonly = ( ( qdf != 0 ) || ( QDISK_ACCESS ( filepath, W_OK ) == -1 ) ) ? 1 : 0;
            /* Jeden zapisovatel na soubor (E25 P2, mediafile_writer.h): do
             * souboru už zapisuje jiné médium (RAM disk, FDD, druhá mechanika
             * karty) - obraz se vloží chráněný proti zápisu. */
            {
                st_FDC_FILEID wid;
                memset ( &wid, 0x00, sizeof ( wid ) );
                fdc_fileid_init ( &wid, filepath );
                const char *who = mediafile_writer_find ( &wid, MEDIAFILE_SUBSYS_QDISK );
                if ( !who && s_qdisk_aux.handler_valid && s_qdisk_aux.storage_mode != QDISK_STORAGE_DISCARD
                     && fdc_fileid_same ( &s_qdisk_aux.fileid, &wid ) ) {
                    who = "the second Quick Disk drive of the card";
                };
                fdc_fileid_clear ( &wid );
                g_qdisk.shared_readonly = who ? 1 : 0;
                if ( who ) {
                    fprintf ( stderr, "Quick Disk: image '%s' is written by %s; it is inserted write-protected\n",
                              filepath, who );
                };
            }
            g_qdisk.readonly = ( g_qdisk.user_readonly || g_qdisk.fs_readonly || g_qdisk.shared_readonly ) ? 1 : 0;
            readonly_effective = g_qdisk.readonly;
            read_only_flag = readonly_effective ? QDSTS_IMG_READONLY : 0;

            /* Naplnime filename ULOZIT pred open - pro pripadnou diagnostiku
             * pri selhani a pro pozdejsi flush. */
            size_t maxlen = sizeof ( g_qdisk.filename ) - 1;
            strncpy ( g_qdisk.filename, filepath, maxlen );
            g_qdisk.filename[maxlen] = 0x00;

            /* Faze 3 / Faze 5: volba storage mode. Override (>= 0) ma prednost
             * pred CFGELM hodnotou - pouziva se z UNICARD branch (force CACHED).
             * Jinak parse z INI. DIRECT = file_driver (write-through na FILE*);
             * CACHED / DISCARD = oba memory_driver, rozdil je az v
             * qdisk_sync_drive() (DISCARD se nikdy nesynchronizuje zpet). */
            if ( mode_override >= 0 ) {
                g_qdisk.storage_mode = (en_QDISK_STORAGE_MODE) mode_override;
            } else {
                g_qdisk.storage_mode = qdisk_parse_storage_mode ( cfgelement_get_text_value ( g_elm_storage_mode ) );
            };

            st_DRIVER *driver;
            st_HANDLER *h;
            if ( qdf < 0 ) {
                /* soubor QDF nejde přečíst nebo převést - chyba níže */
                driver = &g_memory_driver_static;
                h = NULL;
            } else if ( qdf > 0 ) {
                /* QDF: vždy kopie v paměti (CACHED), do souboru se nezapisuje */
                g_qdisk.storage_mode = QDISK_STORAGE_CACHED;
                driver = &g_memory_driver_static;
                h = generic_driver_open_memory ( &g_qdisk.handler, driver, (uint32_t) qdf_stream_size );
                if ( ( h != NULL ) && ( driver->err == GENERIC_DRIVER_ERROR_NONE ) && ( g_qdisk.handler.err == HANDLER_ERROR_NONE ) ) {
                    memcpy ( g_qdisk.handler.spec.memspec.ptr, qdf_stream, qdf_stream_size );
                };
            } else if ( g_qdisk.storage_mode == QDISK_STORAGE_DIRECT ) {
                driver = &g_file_driver;
                en_FILE_DRIVER_OPEN_MODE om = readonly_effective ? FILE_DRIVER_OPMODE_RO : FILE_DRIVER_OPMODE_RW;
                h = generic_driver_open_file ( &g_qdisk.handler, driver, (char*) filepath, om );
            } else {
                driver = &g_memory_driver_static;
                h = generic_driver_open_memory_from_file ( &g_qdisk.handler, driver, (char*) filepath );
            };
            g_free ( qdf_stream );

            if ( qdf < 0 ) {
                fprintf ( stderr, "%s(%d): failed to read QDF image '%s': %s\n", __FILE__, __LINE__, filepath, qdf_reason );
                baseui_error ( "Can't read QDF image '%s': %s", filepath, qdf_reason );
                g_qdisk.filename[0] = 0x00;
                qdisk_mount_state_clear ( );
                if ( ! suppress_cfg_write ) {
                    cfgelement_set_text_value ( g_elm_std_fp, "" );
                };
            } else if ( ( h == NULL ) || ( driver->err != GENERIC_DRIVER_ERROR_NONE ) || ( g_qdisk.handler.err != HANDLER_ERROR_NONE ) ) {
                fprintf ( stderr, "%s(%d): failed to open QD image '%s': %s\n",
                          __FILE__, __LINE__, filepath,
                          generic_driver_error_message ( &g_qdisk.handler, driver ) );
                baseui_error ( "Can't open file '%s': %s", filepath,
                               generic_driver_error_message ( &g_qdisk.handler, driver ) );
                g_qdisk.filename[0] = 0x00;
                qdisk_mount_state_clear ( );
                if ( ! suppress_cfg_write ) {
                    cfgelement_set_text_value ( g_elm_std_fp, "" );
                };
            } else {
                g_qdisk.handler_valid = 1;
                /* Identita souboru z okamžiku vložení: podle ní se pozná,
                 * zda `filename` při ukládání pořád označuje tento soubor. */
                qdisk_image_origin_clear ( );
                g_qdisk.file_backed = 1;
                fdc_fileid_init ( &g_qdisk.fileid, filepath );
                generic_driver_set_handler_readonly_status ( &g_qdisk.handler, readonly_effective );
                g_qdisk.status = QDSTS_IMG_READY | QDSTS_HEAD_HOME | read_only_flag;
                /* nové vložení (i téže cesty): dřívější souhlas se zahozením neplatí */
                qd_note_medium_change ( );
                if ( ! suppress_cfg_write ) {
                    cfgelement_set_text_value ( g_elm_std_fp, (char*) filepath );
                };
            };
        } else {
            if ( ! suppress_cfg_write ) {
                cfgelement_set_text_value ( g_elm_std_fp, "" );
            };
        };

    } else {
        g_qdisk.status = QDSTS_NO_DISC;
    };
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
        if ( ( QDISK_ACCESS ( pathdup, F_OK ) == -1 ) && qdisk_path_is_qdf_name ( pathdup ) ) {
            /* Nový obraz vzniká ve formátu MZQ (qdisk_create_image()); se
             * jménem .qdf by vznikl zapisovatelný MZQ, který se tváří jako
             * QDF. Emulátor QDF zapisovat neumí, proto ho nevytváří. */
            fprintf ( stderr, "%s(%d): refusing to create a new Quick Disk image '%s' with the .qdf extension\n",
                      __FILE__, __LINE__, pathdup );
            baseui_error ( "Can't create '%s': a new Quick Disk image is created in the MZQ format, use the .mzq extension (QDF images can only be read)",
                           pathdup );
            rc = -2;
        } else {
            if ( QDISK_ACCESS ( pathdup, F_OK ) == -1 ) {
                /* soubor neexistuje - vyrobime novy */
                qdisk_create_image ( pathdup );
            };
            qdisk_open_image ( pathdup );
            ui_qdisk_set_std_path ( cfgelement_get_text_value ( g_elm_std_fp ) );
        };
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
    qdisk_open_image_internal ( pathdup, -1, readonly ? 1 : 0, 1 );
    ui_qdisk_set_std_path ( g_qdisk.filename );
    g_free ( pathdup );
    return 0;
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
         * i QDF (QDF jen pro čtení), pak jednotlivé přípony. */
        fch = baseui_filechooser_open_rw_file(BASEUI_FCHOOSER_CAT_QDISK, _("Select an existing .MZQ or .QDF file or create a new QD image"),
                                              "Quick Disk (*.mzq *.qdf){.mzq,.qdf}, .mzq, .qdf", NULL, NULL, cfgelement_get_text_value ( g_elm_std_fp ), qdisk_ui_mount_cb, NULL);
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
 * @post Při 0: `user_readonly` = value; `readonly` = user || fs || shared.
 */
int qdisk_set_write_protected ( int value ) {
    int new_user_ro = value ? 1 : 0;

#ifdef COMPILE_FOR_EMULATOR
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
        if ( g_qdisk.readonly && !g_qdisk.fs_readonly && g_qdisk.handler_valid && g_qdisk.file_backed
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
            if ( 0 != mediafile_reload_memory_copy ( ms->ptr, ms->size, g_qdisk.filename ) ) {
                fprintf ( stderr, "Quick Disk: the image '%s' cannot be read again; it stays write-protected\n",
                          g_qdisk.filename );
                return -2;
            };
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
    if ( !new_user_ro ) g_qdisk.shared_readonly = 0;
    g_qdisk.readonly = ( g_qdisk.user_readonly || g_qdisk.fs_readonly || g_qdisk.shared_readonly ) ? 1 : 0;

    /* Propagace effective stavu do status flagu a do handleru. */
    if ( g_qdisk.readonly ) {
        g_qdisk.status |= QDSTS_IMG_READONLY;
    } else {
        g_qdisk.status &= ~QDSTS_IMG_READONLY;
    };
    if ( g_qdisk.handler_valid ) {
        generic_driver_set_handler_readonly_status ( &g_qdisk.handler, g_qdisk.readonly );
    };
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
    uint8_t retval;

    /* pokud neni pripojen img - jdeme pryc */
    if ( 0 == ( q->status & QDSTS_IMG_READY ) ) {
        return 0xff;
    };

    /* pokud nebezi motor - jdeme pryc */
    if ( ( q->channel[ QDSIO_CHANNEL_B ].Wreg[ QDSIO_REGADDR_5 ] & 0x80 ) == 0x00 ) {
        return 0xff;
    };


    if ( QDISK_IMAGE_MAX_SIZE <= q->image_position ) {
        if ( QDISK_IMAGE_MAX_SIZE == q->image_position ) q->image_position++;
        return 0xff;
    };


    if ( ( q->type == QDISK_TYPE_IMAGE ) || ( q->type == QDISK_TYPE_UNICARD ) ) {

#ifdef COMPILE_FOR_EMULATOR
        retval = 0xff;
        if ( q->handler_valid ) {
            if ( EXIT_SUCCESS != generic_driver_read ( &q->handler, q->image_position, &retval, 1 ) ) {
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

            } else if ( 24 >= q->image_position ) {
                /* mzf ftype, fname[16], 0x0d */
                FS_LAYER_FREAD ( q->mzf_fp, &retval, 1, &readlen );

                if ( 1 != readlen ) {
                    DBGPRINTF ( DBGERR, "fread() error\n" );
                };

                q->image_position++;

            } else if ( 26 >= q->image_position ) {
                /* 2 bajty unused */
                retval = 0x00;
                q->image_position++;

            } else if ( 70 >= q->image_position ) {
                /* size, start, exec, comment[38] */
                FS_LAYER_FREAD ( q->mzf_fp, &retval, 1, &readlen );

                if ( 1 != readlen ) {
                    DBGPRINTF ( DBGERR, "fread() error\n" );
                };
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
 * @brief Smí se teď na médium mechaniky zapisovat (obraz, bez ochrany, motor, výstup kanálu A)?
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

    return 1;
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

            if ( ( ( q->image_position >= 7 ) && ( q->image_position < 25 ) ) || ( ( q->image_position >= 27 ) && ( q->image_position < 71 ) ) ) {

                if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( q->mzf_fp, &value, 1, &len ) ) {
                    DBGPRINTF ( DBGERR, "fwrite() error\n" );
                };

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

                    qdisk_virt_close_mzf ( );



                    size_t i;
                    for ( i = 0; i < sizeof ( q->virt_saved_filename ) - 4; i++ ) {
                        if ( mzf_fname [ i ] < 0x20 ) break;
                        q->virt_saved_filename [ i ] = sharpmz_cnv_from ( mzf_fname [ i ] );
                    };
                    q->virt_saved_filename [ i ] = 0x00;
                    strcat ( q->virt_saved_filename, ".mzf" );

                    char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );
                    if ( 0 != baseui_tools_file_rename ( dirpath, QDISK_VIRT_TEMP_FNAME, q->virt_saved_filename ) ) {
                        DBGPRINTF ( DBGERR, "rename() error\n" );
                    };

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

            channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x01; /* v prijimacim bufferu je alespon jeden bajt */
            channel->Rreg [ QDSIO_REGADDR_0 ] |= 0x04; /* output buffer je prazdny */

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
            if ( QDISK_IMAGE_MAX_SIZE < q->image_position ) {
                channel->Rreg [ QDSIO_REGADDR_1 ] |= 0x40; /* CTS 1: CRC error */
            } else {
                channel->Rreg [ QDSIO_REGADDR_1 ] &= ~0x40;
            };

            retval = channel->Rreg [ channel->REG_addr & 0x03 ];

            //printf ( "%s(): channel: '%c', port: 0x%02x, retval: 0x%02x, (PC = 0x%04x)\n", __func__, channel->name, SIO_addr + 0xf4, retval, z80ex_get_reg ( g_mz800_main.cpu, regPC ) );

            break;

        case QDSIO_ADDR_CTRL_B:

            if ( q->status & QDSTS_HEAD_HOME ) {
                channel->Rreg [ QDSIO_REGADDR_0 ] = 0x08;
            } else {
                channel->Rreg [ QDSIO_REGADDR_0 ] = 0x00;
            };

            if ( ( q->channel[ QDSIO_CHANNEL_A ].Wreg[ QDSIO_REGADDR_5 ] & 0x1a ) == 0x0a ) {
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
            };
            break;

        case QDSIO_ADDR_DATA_B:
            retval = 0xff;
            break;
    };

    channel->REG_addr = QDSIO_REGADDR_0;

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


    /* zapis na CTRL [ A / B ] */
    if ( SIO_addr & 0x02 ) {

        channel->Wreg[ channel->REG_addr ] = value;

        if ( QDSIO_REGADDR_0 == channel->REG_addr ) {

            channel->REG_addr = value & 0x07;
            en_QDSIO_WR0CMD wr0cmd = ( value >> 3 ) & 0x07;

            /* reset vypoctu CRC odchozich dat */
            if ( ( value & 0xc0 ) == 0x80 ) {
                q->out_crc16 = 0;
            };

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

                                            char *dirpath = cfgelement_get_text_value ( g_elm_virt_fp );
                                            const char *filepath = baseui_tools_build_filepath ( dirpath, QDISK_VIRT_TEMP_FNAME );

                                            if ( FS_LAYER_FR_OK != QDISK_FOPEN ( q->mzf_fp, (char*) filepath, FS_LAYER_FMODE_W ) ) {
                                                DBGPRINTF ( DBGERR, "fopen()\n" );
#ifdef COMPILE_FOR_EMULATOR
                                                baseui_error ( "Can't create open file '%s': %s", filepath, strerror ( errno ) );
#endif
                                            } else {
                                                baseui_tools_free_filepath ( filepath );
                                                q->virt_status = QDISK_VRTSTS_WR_MZFHEAD;
                                            };

                                        } else {
                                            q->virt_status = QDISK_VRTSTS_WR_MZFBODY;

                                            unsigned len;
                                            uint8_t mzf_cmnt[ 104 - 38 ];

                                            memset ( mzf_cmnt, 0x00, sizeof ( mzf_cmnt ) );
                                            if ( FS_LAYER_FR_OK != FS_LAYER_FWRITE ( q->mzf_fp, mzf_cmnt, sizeof ( mzf_cmnt ), &len ) ) {
                                                DBGPRINTF ( DBGERR, "fwrite() error\n" );
                                            };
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
            q->out_crc16 ^= value;
            qd_write_into_drive ( q, value );
        };
    };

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
    if ( g_qdisk.handler_valid && g_qdisk.file_backed && !g_qdisk.readonly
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
        if ( !who && g_qdisk.handler_valid && g_qdisk.file_backed && !g_qdisk.readonly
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
        if ( had ) qdisk_aux_sio_state_set ( &st );
        return 1;
    };
    if ( g_qdisk.connected != QDISK_CONNECTED ) return 0;
    qdisk_open_image_from_buffer_internal ( data, size, label ? label : "", 0, QDISK_STORAGE_DISCARD );
    if ( !( g_qdisk.status & QDSTS_IMG_READY ) ) return 0;
    g_qdisk.image_position = pos;
    g_qdisk.status = ( g_qdisk.status & ~( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC ) ) | bits;
    g_qdisk.out_crc16 = crc;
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
     * pred volanim teto funkce. */
    qdisk_close ( );
    qdisk_open ( );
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
    char *fallback = media_unsaved_rescue_dir ( );
    /* cíl prošel qdisk_save_target_ok(): soubor smazaný za běhu se smí znovu vytvořit */
    if ( EXIT_SUCCESS == generic_driver_save_memory_safe ( &g_qdisk.handler, g_qdisk.filename, fallback,
                                                           GENERIC_DRIVER_SAVE_CREATE_MISSING, &g_qdisk.rescue ) ) {
        g_free ( fallback );
        g_qdisk.handler.spec.memspec.updated = 0;
        return 1;
    };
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
     * karta jen u obrazů jen pro čtení (zavaděč, QDF; E26c S6), ty odmítla
     * už kontrola ochrany výš. */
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