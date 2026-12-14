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


/**
 * @brief Změřené čekání karty na portech 50h a 51h v desetinách taktu T (0.26, MZ-800 PAL).
 *
 * Průměr T navíc proti portu bez zařízení (13h) přes 65 536 přístupů, měřil
 * vývojář firmwaru na kartě s 0.26 přeloženou ze značky V0.26 pro MZ-800 (mail
 * 2026-12-08, UCTEST a IOWAIT, přílohy v emu-experiments
 * `archive/unicard-fw037/research/martin-2026-12-08/`): IN 50h 20,1, IN 51h 22,0,
 * OUT 50h 2,1, OUT 51h 18,5. Index: (addr & 1) | (is_write << 1).
 * Emulátor má 0.26 pro MZ-700 a MZ-1500; tam neměřeno, hlavní smyčka je podle
 * vývojáře stejná [neověřeno]. Zrcadla 52h a 53h jako 50h a 51h [neověřeno:
 * měřené byly jen 50h a 51h; firmware je obsluhuje stejně, `main.c`
 * `IORDPortListAdd(4, "\x50\x51\x52\x53")`].
 */
static const uint16_t c_uc3_026_wait_tenths[4] = {
    201,    /* IN 50h (stav) */
    220,    /* IN 51h (data) */
    21,     /* OUT 50h (příkaz, STSR) */
    185     /* OUT 51h (data) */
};


/**
 * @brief Akumulátory zlomku taktu pro čekání karty (desetiny T, 0 až 9), po jednom pro každý druh přístupu.
 *
 * Invariant: každá položka < 10. Stav karty: nuluje se při zapnutí karty,
 * ukládá se do bloku stavu (snapshot, krok zpět, otisk stavu). Jen emu vlákno.
 */
static uint8_t s_wait_acc[4];


/**
 * @brief Čekací takty přístupu procesoru na port karty (st_UNICARD_FW_DESC.port_wait).
 *
 * Celé takty průměru a k nim jeden takt navíc pokaždé, když akumulátor desetin
 * daného druhu přístupu přeteče přes 10. Průměr přes N přístupů se od
 * změřeného liší nejvýš o 1 T / N.
 * @param addr Port karty (52h a 53h jako 50h a 51h).
 * @param is_write 1 = OUT, 0 = IN.
 * @return Celé takty T navíc.
 */
static unsigned uc3_026_port_wait ( en_UNICARD_FW_ADDR addr, int is_write ) {
    const unsigned i = ( (unsigned) addr & 1u ) | ( is_write ? 2u : 0u );
    unsigned t = c_uc3_026_wait_tenths[i] / 10u;
    unsigned acc = s_wait_acc[i] + c_uc3_026_wait_tenths[i] % 10u;
    if ( acc >= 10u ) {
        acc -= 10u;
        t++;
    }
    s_wait_acc[i] = (uint8_t) acc;
    return t;
}


/**
 * @brief Prodloužení zápisu, který firmware 0.26 odposlouchává (st_UNICARD_FW_DESC.snoop_wait).
 *
 * Seznam zápisů (`main.c` 0.26 `0b8374c`, větev STM32F429): MZ-700
 * (`MZ700_ONLY`) CEh, CFh, E0h až E6h, F0h; MZ-1500 CCh, CEh, CFh, E1h, E3h až
 * E6h, F0h a F1h (`#ifdef MZ1500`); obojí navíc D2h, D3h, D4h a D7h, když při
 * zapnutí karty šel otevřít kořen SD (uc3_026_repo_sd_ready()).
 *
 * Délky podle vývojáře firmwaru (mail 2026-12-08): dispečer 0.26 až 0.36 zapne
 * /WAIT první instrukcí a pustí ho až obsluha. Porty ze skupin CCh až CFh,
 * E0h až E3h a D0h až D7h obsluha pouští hned na začátku: +1 T (změřil
 * vývojář s 0.36 na MZ-800 na zápisech borderu; pro 0.26 [neověřeno]).
 * Z D0h až D7h jsou v seznamu jen D2h, D3h, D4h a D7h a jen s čitelnou SD.
 * E4h až E7h pouští až po přečtení dat ze sběrnice, tedy později: +2 T
 * [neověřeno pro 0.26]. Číslo je z našeho měření G8 na MZ-700 PAL
 * (`OUT 0E4h` +2 T, báze `hw-measurement/vysledky.md` oddíl 26), které podle
 * Michala (2026-12-09) proběhlo s mnohem starším firmwarem karty, ne s 0.26
 * (verze neznámá); totéž měření na MZ-1500 (`OUT 0E4h` +1 T, oddíl 27) je
 * jiná verze firmwaru. 0.26 tedy změřená není. F0h až F3h pouští až po
 * přepočtu palety: neměřeno, nemodeluje se (0 T) [neměřeno].
 * Ostatní porty ze seznamů firmwaru (např. D8h až DFh řadič FDC karty, A9h
 * banka RAM disku, F2h) se neprodlužují [neověřeno].
 * @param addr Celá adresa portu.
 * @return 0, 1 nebo 2 takty T.
 */
static unsigned uc3_026_snoop_wait ( uint16_t addr ) {
    const uint8_t p = (uint8_t) addr;
    int listed = 0;
    if ( g_mzarch_platform_numeric == 700 ) {
        listed = ( p == 0xCE ) || ( p == 0xCF ) || ( ( p >= 0xE0 ) && ( p <= 0xE6 ) ) || ( p == 0xF0 );
    } else if ( g_mzarch_platform_numeric == 1500 ) {
        listed = ( p == 0xCC ) || ( p == 0xCE ) || ( p == 0xCF ) || ( p == 0xE1 )
            || ( ( p >= 0xE3 ) && ( p <= 0xE6 ) ) || ( p == 0xF0 ) || ( p == 0xF1 );
    }
    if ( ( p == 0xD2 || p == 0xD3 || p == 0xD4 || p == 0xD7 ) && uc3_026_repo_sd_ready ( ) ) listed = 1;
    if ( !listed ) return 0;
    if ( ( p >= 0xE4 ) && ( p <= 0xE7 ) ) return 2;
    if ( ( p >= 0xF0 ) && ( p <= 0xF3 ) ) return 0;     /* [neměřeno] */
    return 1;   /* CCh až CFh, E0h až E3h; D2h, D3h, D4h, D7h jen s čitelnou SD */
}


/** @brief Připojení karty = zapnutí karty: repozitář, jednotky podle cfg (FDD, Quick Disk, RAM disk), akumulátory čekání. */
static void uc3_026_connect ( void ) {
    uc3_026_repo_power_on ( );
    uc3_026_repo_units_power_on ( );
    memset ( s_wait_acc, 0, sizeof ( s_wait_acc ) );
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
 * se jmény a adresami; vydáno ve 2.0.8), 9 od T1 mutantu unicard-timing (na
 * konci registry RTC s neplatným časem a akumulátory čekání karty), 10 od
 * E4b mutantu qd-lib (na konci stav stopy QDF druhé mechaniky Quick Disk,
 * unicard_host_qd_aux_track_put()).
 * Blok verze 8 (2.0.8) se načte, RTC drží platný čas jako posun a akumulátory
 * dostanou 0; starší bloky (nevydané) se odmítnou a karta dostane stav po
 * zapnutí. Blok bez stavu stopy (8 a 9): stav stopy se vynuluje.
 */
#define UC3_026_STATE_VERSION   10

/** @brief Nejstarší verze bloku stavu, kterou modul ještě načte (vydaná ve 2.0.8). */
#define UC3_026_STATE_VERSION_MIN   8


/**
 * @brief Uloží stav karty (st_UNICARD_FW_DESC.state_save): verze, repozitář, RTC, akumulátory čekání a stav stopy QDF.
 * @param out Výstup.
 */
static void uc3_026_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, UC3_026_STATE_VERSION );
    uc3_026_repo_state_save ( out );
    uc3_026_repo_rtc_state_save ( out );
    for ( unsigned i = 0; i < 4; i++ ) unicard_state_put_u8 ( out, s_wait_acc[i] );
    unicard_host_qd_aux_track_put ( out );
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
    memset ( s_wait_acc, 0, sizeof ( s_wait_acc ) );
    if ( !data ) {
        uc3_026_net_detach ( );
        return 0;
    }
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, data, len );
    int res = -1;
    const uint8_t version = unicard_state_get_u8 ( &r );
    if ( ( version >= UC3_026_STATE_VERSION_MIN ) && ( version <= UC3_026_STATE_VERSION ) ) {
        res = uc3_026_repo_state_load ( &r );
        if ( res >= 0 ) {
            if ( version >= 9 ) {
                uc3_026_repo_rtc_state_load ( &r );
                for ( unsigned i = 0; i < 4; i++ ) {
                    const uint8_t a = unicard_state_get_u8 ( &r );
                    s_wait_acc[i] = ( a < 10 ) ? a : 0;
                }
            } else {
                uc3_026_repo_rtc_state_load ( NULL );
            }
            /* stav stopy QDF druhé mechaniky (od verze 10), jinak vynulovat */
            unicard_host_qd_aux_track_get ( ( version >= 10 ) ? &r : NULL );
        }
    }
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
    .port_wait = uc3_026_port_wait,
    .snoop_wait = uc3_026_snoop_wait,
};
