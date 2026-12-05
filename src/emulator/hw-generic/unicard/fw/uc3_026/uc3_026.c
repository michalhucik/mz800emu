/*
 * File:   uc3_026.c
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
 * @file uc3_026.c
 * @brief Modul firmwaru uc3 0.26 (Unicard mk3b): popisovač a runtime na SD.
 *
 * Firmware je v emulátoru pro MZ-700 a MZ-1500. Runtime na SD:
 * zavaděč SC3SROM (`mzfloader.mzq`, zabalený z vestavěného MZF), manažer
 * V2.11b pro daný stroj (`mgr800.mzf`, `mgr700.mzf`, `mgr1500.mzf`)
 * a `mzfloader.cfg` s cestou k manažeru. Když `mzfloader.mzq` chybí,
 * Quick Disk zavede náhradní program SDERR.
 *
 * Repozitář je věrný přenos vydané 0.26 (`0b8374c`, sestavení pro MZ-1500)
 * včetně jejích chyb (uc3_026_repo.c), síť (TCP a DNS) nad vrstvou
 * hostitele je v uc3_026_net.c; vědomé odchylky jsou v
 * devdoc/unicard/firmware-moduly.md.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "unicard/unicard.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "uc3_026.h"
#include "uc3_026_repo.h"
#include "uc3_026_net.h"
#include "MGR800_V211B_MZF.h"
#include "MGR700_V211B_MZF.h"
#include "MGR1500_V211B_MZF.h"
#include "SC3SROM_MZF.h"
#include "SDERR800_MZF.h"
#include "SDERR1500_MZF.h"


/** @brief Manažer V2.11b pro MZ-800. */
#define UC3_026_MGR800_MZF      "mgr800.mzf"
/** @brief Manažer V2.11b pro MZ-700. */
#define UC3_026_MGR700_MZF      "mgr700.mzf"
/** @brief Manažer V2.11b pro MZ-1500 (a ostatní stroje). */
#define UC3_026_MGR1500_MZF     "mgr1500.mzf"

/** @brief Jméno zavaděče v hlavičce MZF uvnitř `mzfloader.mzq`. */
#define UC3_026_LOADER_NAME     "SC3SROM"


/**
 * @brief Firmware je v emulátoru pro MZ-700 a MZ-1500.
 *
 * Na MZ-800 ho nahradil vydaný firmware 0.37 (rozhodnutí R1 plánu
 * unicard-fw037: 0.26 pro MZ-800 nikdy nevyšla).
 * @param platform_numeric Stroj.
 * @return 1 pro 700 a 1500, jinak 0.
 */
static int uc3_026_available_on ( int platform_numeric ) {
    return ( platform_numeric == 700 || platform_numeric == 1500 ) ? 1 : 0;
}


/** @brief Připojení karty = zapnutí karty: repozitář, jednotky podle cfg (FDD, Quick Disk, RAM disk). */
static void uc3_026_connect ( void ) {
    uc3_026_repo_power_on ( );
    uc3_026_repo_units_power_on ( );
}


/** @brief Reset MZ (emu_FS_reset): repozitář beze změny, Quick Disk karty znovu podle `qd.cfg`. */
static void uc3_026_mz_reset ( void ) {
    uc3_026_repo_mz_reset ( );
    uc3_026_repo_units_mz_reset ( );
}


/** @brief Odpojení karty: zařízení zpět uživateli, pak repozitář (zápis cache, zavření souborů), síť od vrstvy hostitele. */
static void uc3_026_disconnect ( void ) {
    uc3_026_repo_units_release ( );
    uc3_026_repo_power_off ( );
    uc3_026_net_detach ( );
}


/**
 * @brief Manažer V2.11b pro aktuální stroj.
 * @param[out] data Obsah MZF (může být NULL).
 * @param[out] size Velikost MZF (může být NULL).
 * @return Jméno souboru v `{SD}/unicard/`.
 */
static const char* uc3_026_mgr_for_platform ( const uint8_t **data, uint32_t *size ) {
    const uint8_t *d;
    uint32_t sz;
    const char *name;
    if ( g_mzarch_platform_numeric == 800 ) {
        d = c_UNICARD_MGR800_V211B_MZF;
        sz = UNICARD_MGR800_V211B_MZF_SIZE;
        name = UC3_026_MGR800_MZF;
    } else if ( g_mzarch_platform_numeric == 700 ) {
        d = c_UNICARD_MGR700_V211B_MZF;
        sz = UNICARD_MGR700_V211B_MZF_SIZE;
        name = UC3_026_MGR700_MZF;
    } else {
        /* MZ-1500 (a fallback pro ostatní mzarch). */
        d = c_UNICARD_MGR1500_V211B_MZF;
        sz = UNICARD_MGR1500_V211B_MZF_SIZE;
        name = UC3_026_MGR1500_MZF;
    };
    if ( data ) *data = d;
    if ( size ) *size = sz;
    return name;
}


/**
 * @brief Vytvoří chybějící runtime: `{SD}/unicard/`, zavaděč, manažer a cfg.
 * @param sd_root Kořen SD (UTF-8).
 * @return EXIT_SUCCESS / EXIT_FAILURE.
 */
static int uc3_026_runtime_install ( const char *sd_root ) {
    int ret;
    char *dirpath = (char*) sd_root;

    printf ( "%s():%d Unicard - SD root: '%s', fw=%s\n", __func__, __LINE__, dirpath, "uc3" );

    ret = unicard_init_sd_dir ( dirpath, "Unicard - create SD root" );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    char *unimgr_dir = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, NULL );
    ret = unicard_init_sd_dir ( unimgr_dir, "Unicard - create unimgr directory" );
    g_free ( unimgr_dir );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    /* mzfloader.mzq: zavaděč SC3SROM (V2.11b ekosystém) zabalený do MZQ. */
    {
        uint8_t mzq_buff[92 + 0x10000];  /* max MZQ = 92 hlavička + 64 KB body */
        uint32_t mzq_size = unicard_make_mzq_from_mzf (
            c_UNICARD_SC3SROM_MZF, UNICARD_SC3SROM_MZF_SIZE, mzq_buff, sizeof ( mzq_buff ) );
        if ( mzq_size == 0 ) {
            fprintf ( stderr, "%s():%d - failed to build MZQ from embedded MZF\n", __func__, __LINE__ );
            return EXIT_FAILURE;
        }
        char *filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
        ret = unicard_init_sd_file ( filepath, mzq_buff, mzq_size );
        g_free ( filepath );
        if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;
    }

    /* Manager V2.11b pro daný stroj (oprava V2.11b z prosince 2021 mj.
     * přidává podporu HDF/SASI mountu). */
    const uint8_t *mgr_data;
    uint32_t mgr_size;
    const char *mgr_name = uc3_026_mgr_for_platform ( &mgr_data, &mgr_size );

    char *filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, mgr_name, NULL );
    ret = unicard_init_sd_file ( filepath, mgr_data, mgr_size );
    g_free ( filepath );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    return unicard_init_sd_loader_cfg ( dirpath, mgr_name );
}


/**
 * @brief Patří runtime v `{SD}/unicard/` firmwaru uc3 0.26?
 *
 * Ano, když existuje manažer V2.11b pro aktuální stroj, `mzfloader.mzq`
 * nese zavaděč SC3SROM a `mzfloader.cfg` ukazuje na ten manažer.
 *
 * @param unimgr_dir Cesta k `{SD}/unicard/`.
 * @return 1 ano, 0 ne.
 */
static int uc3_026_runtime_is_mine ( const char *unimgr_dir ) {
    const char *mgr_name = uc3_026_mgr_for_platform ( NULL, NULL );
    char *mgr_path = g_build_filename ( unimgr_dir, mgr_name, NULL );
    int mgr_ok = g_file_test ( mgr_path, G_FILE_TEST_IS_REGULAR );
    g_free ( mgr_path );
    if ( !mgr_ok ) return 0;
    if ( !unicard_runtime_loader_is ( unimgr_dir, UC3_026_LOADER_NAME ) ) return 0;
    if ( !unicard_runtime_cfg_points_to ( unimgr_dir, mgr_name ) ) return 0;
    return 1;
}


/**
 * @brief Náhradní zavaděč SDERR pro Quick Disk, když `mzfloader.mzq` chybí.
 *
 * MZ-1500 dostane SDERR-1500, MZ-800, MZ-700 a ostatní SDERR-800.
 *
 * @param out_buff Výstupní buffer.
 * @param out_buff_size Velikost bufferu.
 * @return Délka obrazu MZQ, 0 při chybě.
 */
static uint32_t uc3_026_fallback_loader ( uint8_t *out_buff, uint32_t out_buff_size ) {
    const uint8_t *src_mzf;
    uint32_t src_mzf_size;

    if ( g_mzarch_platform_numeric == 1500 ) {
        src_mzf      = c_UNICARD_SDERR1500_MZF;
        src_mzf_size = UNICARD_SDERR1500_MZF_SIZE;
    } else {
        /* MZ-800 i MZ-700 sdílí SDERR-800. Ostatní (neznámé) mzarch
         * platformy taky zkusí SDERR-800 jako rozumný default. */
        src_mzf      = c_UNICARD_SDERR800_MZF;
        src_mzf_size = UNICARD_SDERR800_MZF_SIZE;
    }

    return unicard_make_mzq_from_mzf ( src_mzf, src_mzf_size, out_buff, out_buff_size );
}


/**
 * @brief Verze formátu bloku stavu modulu (první bajt bloku).
 *
 * 2 od E9 (repozitář nad unicard_ff), 3 od E9b (jednotky RAM disk a Quick
 * Disk), 4 od E9c (SIO a hlava druhé mechaniky Quick Disk na MZ-1500),
 * 5 od E9d (výměna obrazu Quick Disku karty: cesta na kartě, WR5, odpočet),
 * 6 od E9e (Quick Disk karty bez souboru po neúspěšné výměně a jeho médium),
 * 7 od E5b (DNS bez dns_tmr: tabulka bez termínů vypršení a bez počátku mřížky),
 * 8 od E7b-6 (síť s kabelem: rozhraní lwIP, pool pcb, buffer TCP, tabulka DNS
 * se jmény a adresami).
 * Starší bloky (nevydané) se odmítnou a karta dostane stav po zapnutí.
 */
#define UC3_026_STATE_VERSION   8


/**
 * @brief Uloží stav karty (st_UNICARD_FW_DESC.state_save): verze a repozitář.
 * @param out Výstup.
 */
static void uc3_026_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, UC3_026_STATE_VERSION );
    uc3_026_repo_state_save ( out );
}


/**
 * @brief Nastaví stav karty podle bloku (st_UNICARD_FW_DESC.state_load).
 *
 * NULL (karta odpojená, jiný firmware) síť odpojí od vrstvy hostitele.
 * @param data Blok, NULL = stav po zapnutí.
 * @param len Délka.
 * @return 0 obnoveno, 1 obnoveno bez chybějícího souboru nebo adresáře, -1 chybný blok (stav po zapnutí).
 */
static int uc3_026_state_load ( const uint8_t *data, size_t len ) {
    uc3_026_repo_power_on_nowrite ( );
    if ( !data ) {
        uc3_026_net_detach ( );
        return 0;
    }
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, data, len );
    int res = -1;
    if ( unicard_state_get_u8 ( &r ) == UC3_026_STATE_VERSION ) res = uc3_026_repo_state_load ( &r );
    if ( res < 0 || r.err ) {
        uc3_026_repo_power_on_nowrite ( );
        /* stav po zapnutí bez jednotek: druhá mechanika Quick Disk prázdná */
        unicard_host_qd_aux_attach ( NULL );
        return -1;
    }
    return res;
}


/** @brief Soubory runtime, které reinicializace smaže a vytvoří znovu. */
static const char * const g_uc3_026_runtime_files[] = {
    UC3_026_MGR800_MZF,
    UC3_026_MGR700_MZF,
    UC3_026_MGR1500_MZF,
    UNICARD_UNIMGR_MZFLOADER_CFG,
    UNICARD_UNIMGR_MZFLOADER_MZQ,
    NULL
};


const st_UNICARD_FW_DESC g_unicard_fw_uc3_026 = {
    .id = "uc3-0.26",
    .label = "uc3 (v0.26)",
    .runtime_label = "mgr V2.11b (uc3)",
    .legacy_code = 1,
    .mirror_ports = 1,
    .network_port = 1,
    .available_on = uc3_026_available_on,
    .connect = uc3_026_connect,
    .disconnect = uc3_026_disconnect,
    .reset = uc3_026_mz_reset,
    .write = uc3_026_repo_write,
    .write_ex = uc3_026_repo_write_ex,
    .read = uc3_026_repo_read,
    .port_write = uc3_026_repo_port_write,
    .state_save = uc3_026_state_save,
    .state_load = uc3_026_state_load,
    .runtime_install = uc3_026_runtime_install,
    .runtime_is_mine = uc3_026_runtime_is_mine,
    .runtime_files = g_uc3_026_runtime_files,
    .fallback_loader = uc3_026_fallback_loader,
    .qd_wr5b = uc3_026_repo_qd_wr5b,
    .frame = uc3_026_repo_frame,
};
