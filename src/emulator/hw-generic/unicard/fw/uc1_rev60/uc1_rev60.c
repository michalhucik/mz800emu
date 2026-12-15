/*
 * File:   uc1_rev60.c
 * Author: Michal Hucik <hucik@ordoz.com>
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

/**
 * @file uc1_rev60.c
 * @brief Modul firmwaru uc1 (MZ800UKP1, revize 60): popisovač a runtime na SD.
 *
 * Firmware existuje jen pro MZ-800. Runtime na SD: zavaděč UNIBOOT V2.0
 * (`mzfloader.mzq`, zabalený z vestavěného MZF), manažer V2.4
 * (`mgr.mzf`) a `mzfloader.cfg` s cestou k manažeru.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "unicard/unicard.h"
#include "uc1_rev60.h"
#include "uc1_rev60_repo.h"
#include "MGR_V24_MZF.h"
#include "MZFLOADER_MZF.h"


/** @brief Jméno souboru manažeru V2.4 v `{SD}/unicard/`. */
#define UC1_REV60_MGR_MZF       "mgr.mzf"

/** @brief Jméno zavaděče v hlavičce MZF uvnitř `mzfloader.mzq`. */
#define UC1_REV60_LOADER_NAME   "UNIBOOT V2.0"


/**
 * @brief Firmware rev.60 existuje jen pro MZ-800.
 * @param platform_numeric Stroj.
 * @return 1 pro 800, jinak 0.
 */
static int uc1_rev60_available_on ( int platform_numeric ) {
    return ( platform_numeric == 800 ) ? 1 : 0;
}


/** @brief Připojení karty: stav repozitáře po zapnutí. */
static void uc1_rev60_connect ( void ) {
    uc1_rev60_repo_init ( );
}


/**
 * @brief Vytvoří chybějící runtime: `{SD}/unicard/`, zavaděč, manažer a cfg.
 * @param sd_root Kořen SD (UTF-8).
 * @return EXIT_SUCCESS / EXIT_FAILURE.
 */
static int uc1_rev60_runtime_install ( const char *sd_root ) {
    int ret;
    char *dirpath = (char*) sd_root;

    printf ( "%s():%d Unicard - SD root: '%s', fw=%s\n", __func__, __LINE__, dirpath, "uc1" );

    ret = unicard_init_sd_dir ( dirpath, "Unicard - create SD root" );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    char *unimgr_dir = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, NULL );
    ret = unicard_init_sd_dir ( unimgr_dir, "Unicard - create unimgr directory" );
    g_free ( unimgr_dir );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    /* mzfloader.mzq: klasický UNIBOOT V2.0 (rev.60 ekosystém) zabalený do MZQ. */
    {
        uint8_t mzq_buff[92 + 0x10000];  /* max MZQ = 92 hlavička + 64 KB body */
        uint32_t mzq_size = unicard_make_mzq_from_mzf (
            c_UNICARD_MZFLOADER_MZF, UNICARD_MZFLOADER_MZF_SIZE, mzq_buff, sizeof ( mzq_buff ) );
        if ( mzq_size == 0 ) {
            fprintf ( stderr, "%s():%d - failed to build MZQ from embedded MZF\n", __func__, __LINE__ );
            return EXIT_FAILURE;
        }
        char *filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
        ret = unicard_init_sd_file ( filepath, mzq_buff, mzq_size );
        g_free ( filepath );
        if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;
    }

    /* Manager V2.4. */
    char *filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, UC1_REV60_MGR_MZF, NULL );
    ret = unicard_init_sd_file ( filepath, c_UNICARD_MGR_V24_MZF, UNICARD_MGR_V24_MZF_SIZE );
    g_free ( filepath );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    return unicard_init_sd_loader_cfg ( dirpath, UC1_REV60_MGR_MZF );
}


/**
 * @brief Patří runtime v `{SD}/unicard/` firmwaru rev.60?
 *
 * Ano, když existuje `mgr.mzf`, `mzfloader.mzq` nese zavaděč UNIBOOT V2.0
 * a `mzfloader.cfg` ukazuje na `/unicard/mgr.mzf`.
 *
 * @param unimgr_dir Cesta k `{SD}/unicard/`.
 * @return 1 ano, 0 ne.
 */
static int uc1_rev60_runtime_is_mine ( const char *unimgr_dir ) {
    char *mgr_path = g_build_filename ( unimgr_dir, UC1_REV60_MGR_MZF, NULL );
    int mgr_ok = g_file_test ( mgr_path, G_FILE_TEST_IS_REGULAR );
    g_free ( mgr_path );
    if ( !mgr_ok ) return 0;
    if ( !unicard_runtime_loader_is ( unimgr_dir, UC1_REV60_LOADER_NAME ) ) return 0;
    if ( !unicard_runtime_cfg_points_to ( unimgr_dir, UC1_REV60_MGR_MZF ) ) return 0;
    return 1;
}


/** @brief Verze formátu bloku stavu modulu (první bajt bloku): jen repozitář. */
#define UC1_REV60_STATE_VERSION   1

/** @brief Verze bloku s posunem hodin (u32) mezi bajtem verze a repozitářem. */
#define UC1_REV60_STATE_VERSION_RTC   2


/**
 * @brief Uloží stav karty (st_UNICARD_FW_DESC.state_save): verze, posun hodin a repozitář.
 *
 * Bez nastavených hodin (posun 0) zapíše blok verze 1: je stejný jako ve
 * vydaných verzích, takže ho načtou a otisky stavu v záznamech vstupů sedí.
 * @param out Výstup.
 */
static void uc1_rev60_state_save ( GByteArray *out ) {
    const uint32_t rtc_offset = uc1_rev60_repo_rtc_offset ( );
    if ( rtc_offset != 0 ) {
        unicard_state_put_u8 ( out, UC1_REV60_STATE_VERSION_RTC );
        unicard_state_put_u32 ( out, rtc_offset );
    } else {
        unicard_state_put_u8 ( out, UC1_REV60_STATE_VERSION );
    }
    uc1_rev60_repo_state_save ( out );
}


/**
 * @brief Nastaví stav karty podle bloku (st_UNICARD_FW_DESC.state_load).
 *
 * Čte verze 1 (hodiny karty = hodiny hostitele) a 2. Bez bloku a s chybným
 * blokem se posun hodin nemění: hodiny běží dál i po vypnutí karty.
 * @param data Blok, NULL = stav po zapnutí.
 * @param len Délka.
 * @return 0 obnoveno, 1 obnoveno bez chybějícího souboru nebo adresáře, -1 chybný blok (stav po zapnutí).
 */
static int uc1_rev60_state_load ( const uint8_t *data, size_t len ) {
    uc1_rev60_repo_power_on_nowrite ( );
    if ( !data ) return 0;
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, data, len );
    int res = -1;
    uint8_t version = unicard_state_get_u8 ( &r );
    uint32_t rtc_offset = ( version == UC1_REV60_STATE_VERSION_RTC ) ? unicard_state_get_u32 ( &r ) : 0;
    if ( version == UC1_REV60_STATE_VERSION || version == UC1_REV60_STATE_VERSION_RTC ) res = uc1_rev60_repo_state_load ( &r );
    if ( res < 0 || r.err ) {
        uc1_rev60_repo_power_on_nowrite ( );
        return -1;
    }
    uc1_rev60_repo_set_rtc_offset ( rtc_offset );
    return res;
}


/** @brief Soubory runtime, které reinicializace smaže a vytvoří znovu. */
static const char * const g_uc1_rev60_runtime_files[] = {
    UC1_REV60_MGR_MZF,
    UNICARD_UNIMGR_MZFLOADER_CFG,
    UNICARD_UNIMGR_MZFLOADER_MZQ,
    NULL
};


const st_UNICARD_FW_DESC g_unicard_fw_uc1_rev60 = {
    .id = "uc1-rev60",
    .label = "uc1 (rev.60)",
    .runtime_label = "mgr V2.4 (uc1)",
    .legacy_code = 0,
    .available_on = uc1_rev60_available_on,
    .connect = uc1_rev60_connect,
    .disconnect = uc1_rev60_repo_exit,
    .reset = uc1_rev60_repo_reset,
    .write = uc1_rev60_repo_write_byte,
    .read = uc1_rev60_repo_read_byte,
    .state_save = uc1_rev60_state_save,
    .state_load = uc1_rev60_state_load,
    .runtime_install = uc1_rev60_runtime_install,
    .runtime_is_mine = uc1_rev60_runtime_is_mine,
    .runtime_files = g_uc1_rev60_runtime_files,
    .fallback_loader = NULL,
};
