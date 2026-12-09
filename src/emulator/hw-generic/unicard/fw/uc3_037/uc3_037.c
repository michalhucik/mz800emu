/*
 * File:   uc3_037.c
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
 * @file uc3_037.c
 * @brief Modul firmwaru uc3 0.37 (Unicard mk3b, vydaný firmware pro MZ-800): popisovač a runtime na SD.
 *
 * Firmware 0.37 vyšel jen pro MZ-800 (rozhodnutí R1). Chování repozitáře je
 * přenos zdrojáku vydané verze (unicard-mk3b `2feaff1`) v uc3_037_repo.c nad
 * modelem FatFs unicard_ff, síť nad vrstvou hostitele (unicard_net_host.h)
 * v uc3_037_net.c, uc3_037_net_tcp.c a uc3_037_net_dns.c.
 *
 * Runtime na SD (R5): manažer V2.11b pro MZ-800 (`mgr800.mzf`) a `mzfloader.cfg`
 * s cestou k manažeru; vestavěné MZF je kopie v tomto modulu. Manažer po resetu
 * zavádí zavaděč karty SROM (uc3_037_srom.c) z F8h/F9h a A8h/A9h, když je
 * ROM Disk ve stavu Unicard (romdisk.h, plán R1; dřív volba `boot_srom`, E18,
 * výchozí vypnuto). Jinak (a vždy na výběr
 * v menu Quick Disku) se manažer zavádí přes Quick Disk (RESET a Q) zavaděčem
 * `mzfloader.mzq`: tentýž `SROM_code` zabalený do MZF a MZQ
 * (uc3_037_srom_loader_mzf(); na skutečné kartě takový soubor není). Runtime ho
 * vytvoří, chybí-li na SD, vloží se z paměti (fallback_loader). Aby IPL ROM došla
 * k RAM disku, řadič FDC karty při prázdné mechanice A hlásí v detekci FD jinou
 * hodnotu registru stopy (uc3_037_fdc_track_read()). Emulátor to dělá jen se
 * zapnutou volbou `[UNICARD] fdc_hide_empty`: řadič FDC je v emulátoru
 * zařízení emulátoru (WD279x, R4), ne řadič karty, a bez volby do něj karta
 * nezasahuje (rozhodnutí Michala 2026-12-06; vědomá odchylka od karty, viz
 * docs).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

#include "unicard/unicard.h"
#include "unicard/unicard_ff.h"
#include "unicard/ff_open_mode.h"
#include "uc3_037.h"
#include "uc3_037_repo.h"
#include "uc3_037_net.h"
#include "uc3_037_mgr800_mzf.h"
#include "uc3_037_srom.h"


/** @brief Manažer V2.11b pro MZ-800 na SD. */
#define UC3_037_MGR800_FILE     "mgr800.mzf"
/** @brief Délka jména souboru FatFs karty (`ffconf.h` FF_MAX_LFN 32, pro připojení svazku). */
#define UC3_037_MAX_LFN         32


/**
 * @brief Firmware 0.37 je vydaný jen pro MZ-800 (R1).
 * @param platform_numeric Stroj.
 * @return 1 jen pro 800.
 */
static int uc3_037_available_on ( int platform_numeric ) {
    return ( platform_numeric == 800 ) ? 1 : 0;
}


/**
 * @brief `fd0disabled` (emu_FDC.c:57, 311): -1 = ještě nezjištěno, 0 / 1 = `/unicard/fd0disabled.cfg` není / je.
 *
 * Firmware ho zjistí při prvním čtení registru stopy s hodnotou 5Ah (strana
 * řadiče) a obrazem v mechanice A a pamatuje si ho do příštího zapnutí karty.
 * Přístup jen přes g_atomic_int_get() / g_atomic_int_set(): zapisuje emu
 * vlákno, rozbor ROM disku v menu ho čte z vlákna UI (uc3_037_fdc_hide_drive_a()).
 */
static int s_fd0disabled = -1;


/**
 * @brief Změřené čekání karty na portech 50h a 51h v desetinách taktu T (0.37, MZ-800 PAL).
 *
 * Průměr T navíc proti portu bez zařízení (13h) přes 65 536 přístupů, měřil
 * vývojář firmwaru (mail 2026-12-08, program IOWAIT 1.0, přílohy v
 * emu-experiments `archive/unicard-fw037/research/martin-2026-12-08/`): IN 50h
 * 29,5, IN 51h 33,6, OUT 50h 3,0, OUT 51h 23,6. Index: (addr & 1) | (is_write << 1).
 * Zrcadla 52h a 53h jako 50h a 51h [neověřeno: měřené byly jen 50h a 51h;
 * firmware 52h a 53h obsluhuje stejnou funkcí, `main.c` `IORDPortListAdd`].
 * Rozptyl jednotlivých přístupů neuveden; emulátor dává celé takty
 * s akumulátorem zlomku (uc3_037_port_wait()).
 */
static const uint16_t c_uc3_037_wait_tenths[4] = {
    295,    /* IN 50h (stav) */
    336,    /* IN 51h (data) */
    30,     /* OUT 50h (příkaz, STSR) */
    236     /* OUT 51h (data) */
};


/**
 * @brief Akumulátory zlomku taktu pro čekání karty (desetiny T, 0 až 9), po jednom pro každý druh přístupu.
 *
 * Invariant: každá položka < 10. Stav karty: nuluje se při zapnutí karty,
 * ukládá se do bloku stavu (snapshot, krok zpět, otisk stavu), aby přehrání
 * záznamu dalo stejné délky přístupů. Jen emu vlákno.
 */
static uint8_t s_wait_acc[4];


/**
 * @brief Čekací takty přístupu procesoru na port karty (st_UNICARD_FW_DESC.port_wait).
 *
 * Deterministicky: celé takty průměru a k nim jeden takt navíc pokaždé, když
 * akumulátor desetin daného druhu přístupu přeteče přes 10. Průměr přes N
 * přístupů se od změřeného liší nejvýš o 1 T / N.
 * @param addr Port karty (52h a 53h jako 50h a 51h).
 * @param is_write 1 = OUT, 0 = IN.
 * @return Celé takty T navíc.
 */
static unsigned uc3_037_port_wait ( en_UNICARD_FW_ADDR addr, int is_write ) {
    const unsigned i = ( (unsigned) addr & 1u ) | ( is_write ? 2u : 0u );
    unsigned t = c_uc3_037_wait_tenths[i] / 10u;
    unsigned acc = s_wait_acc[i] + c_uc3_037_wait_tenths[i] % 10u;
    if ( acc >= 10u ) {
        acc -= 10u;
        t++;
    }
    s_wait_acc[i] = (uint8_t) acc;
    return t;
}


/** @brief Připojení karty = zapnutí karty: repozitář, jednotky podle cfg (E4b), zavaděč SROM podle stavu SD, řadič FDC (emu_FDC_Init). */
static void uc3_037_connect ( void ) {
    uc3_037_repo_power_on ( );
    uc3_037_repo_units_power_on ( );
    uc3_037_srom_power_on ( uc3_037_repo_sd_ready ( ) );
    g_atomic_int_set ( &s_fd0disabled, -1 );
    memset ( s_wait_acc, 0, sizeof ( s_wait_acc ) );
}


/**
 * @brief Čtení registru stopy řadiče FDC karty (emu_FDC.c `emu_FDC_read`, case 1, ř. 1335-1358).
 *
 * Detekce FD v IPL ROM (`@???FD`) zapíše do registru stopy 0A5h a čte ho zpět.
 * Firmware v tu chvíli "lže" FFh, když je mechanika A prázdná nebo na SD je
 * `/unicard/fd0disabled.cfg`: IPL pak disketu nevidí a pokračuje RAM diskem,
 * tedy zavaděčem SROM. Jinak čtení obslouží řadič (WD279x emulátoru, R4).
 *
 * Vědomá odchylka od karty: emulátor "lže" jen se zapnutou volbou
 * `[UNICARD] fdc_hide_empty` (unicard_get_fdc_hide_empty_active(), platí do
 * resetu MZ; nezávislá na ROM disku). Bez ní je WD279x zařízení emulátoru,
 * karta ho nemění a IPL ukáže Floppy i s prázdnou mechanikou A, stejně jako
 * s firmwarem uc1 (rozhodnutí Michala 2026-12-06). `fd0disabled.cfg` se pak
 * také nečte.
 * @param addr Celá adresa portu.
 * @param data Výstup: FFh při "lži".
 * @return UNICARD_FW_PORT_DATA při "lži", jinak UNICARD_FW_PORT_NOT_MINE.
 */
static en_UNICARD_FW_PORT uc3_037_fdc_track_read ( uint16_t addr, uint8_t *data ) {
    if ( !unicard_get_fdc_hide_empty_active ( ) ) return UNICARD_FW_PORT_NOT_MINE;
    uint8_t track = 0;
    int drive0 = 0;
    uint8_t port = unicard_host_fdc_track ( &track, &drive0 );
    /* registr 5Ah na straně řadiče = 0A5h, jak ho zapsal a čte CPU (data invertovaná) */
    if ( !port || ( ( addr & 0xFF ) != port ) || ( track != 0xA5 ) ) return UNICARD_FW_PORT_NOT_MINE;
    if ( drive0 ) {
        int fd0 = g_atomic_int_get ( &s_fd0disabled );
        if ( fd0 < 0 ) {
            fd0 = uc3_037_repo_sd_file_opens ( "/unicard/fd0disabled.cfg" ) ? 1 : 0;
            g_atomic_int_set ( &s_fd0disabled, fd0 );
        };
        if ( !fd0 ) return UNICARD_FW_PORT_NOT_MINE;
    }
    *data = 0xFF;
    return UNICARD_FW_PORT_DATA;
}


/**
 * @brief Skryje karta řadič FDC před IPL i s obrazem v mechanice A? (st_UNICARD_FW_DESC.fdc_hide_drive_a)
 *
 * Jen to, co firmware už zjistil (`s_fd0disabled`); soubor na SD nečte,
 * aby rozbor ROM disku nezměnil stav karty a šel volat z vlákna UI.
 * @return 1 = `/unicard/fd0disabled.cfg` na SD je, 0 = není, -1 = ještě nezjištěno.
 */
static int uc3_037_fdc_hide_drive_a ( void ) {
    const int fd0 = g_atomic_int_get ( &s_fd0disabled );
    return ( fd0 < 0 ) ? -1 : ( fd0 ? 1 : 0 );
}


/**
 * @brief Čtení portů karty mimo 50h až 53h: zavaděč SROM, registr stopy řadiče FDC.
 * @param addr Celá adresa portu.
 * @param data Výstup: bajt.
 * @return Kdo přístup obslouží.
 */
static en_UNICARD_FW_PORT uc3_037_port_read ( uint16_t addr, uint8_t *data ) {
    switch ( addr & 0xFF ) {
        case 0x59:
        case 0xD9:
            return uc3_037_fdc_track_read ( addr, data );
        default:
            return uc3_037_srom_port_read ( addr, data );
    }
}


/** @brief Reset MZ: repozitář (RKEY, síť), zavaděč SROM (emu_SROM_init), Quick Disk karty (emu_QD_init). */
static void uc3_037_mz_reset ( void ) {
    uc3_037_repo_mz_reset ( );
    uc3_037_srom_mz_reset ( );
    uc3_037_repo_units_mz_reset ( );
}


/** @brief Odpojení karty: zařízení emulátoru zpět uživateli, pak repozitář (zápis cache, zavření souborů), síť od vrstvy hostitele. */
static void uc3_037_disconnect ( void ) {
    uc3_037_repo_units_release ( );
    uc3_037_repo_power_off ( );
    uc3_037_net_detach ( );
}


/** @brief Velikost bufferu pro `mzfloader.mzq` 0.37 (hlavička MZQ 92 B a kód 0A5h B s rezervou). */
#define UC3_037_LOADER_MZQ_MAX  512


/**
 * @brief Zavaděč pro Quick Disk jako obraz MZQ: `SROM_code` v MZF (E18).
 *
 * Slouží runtime na SD (`mzfloader.mzq`) i jako náhradní zavaděč, když soubor
 * na SD chybí (st_UNICARD_FW_DESC.fallback_loader).
 * @param out_buff Výstupní buffer.
 * @param out_buff_size Velikost bufferu.
 * @return Délka obrazu MZQ, 0 = chyba.
 */
static uint32_t uc3_037_loader_mzq ( uint8_t *out_buff, uint32_t out_buff_size ) {
    uint8_t mzf[UC3_037_LOADER_MZQ_MAX];
    uint32_t mzf_size = uc3_037_srom_loader_mzf ( mzf, sizeof ( mzf ) );
    if ( mzf_size == 0 ) return 0;
    return unicard_make_mzq_from_mzf ( mzf, mzf_size, out_buff, out_buff_size );
}


/**
 * @brief Vytvoří chybějící runtime: `{SD}/unicard/`, manažer, `mzfloader.mzq` (E18) a `mzfloader.cfg`.
 * @param sd_root Kořen SD (UTF-8).
 * @return EXIT_SUCCESS / EXIT_FAILURE.
 */
static int uc3_037_runtime_install ( const char *sd_root ) {
    int ret;
    char *dirpath = (char*) sd_root;

    ret = unicard_init_sd_dir ( dirpath, "Unicard - create SD root" );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    char *unimgr_dir = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, NULL );
    ret = unicard_init_sd_dir ( unimgr_dir, "Unicard - create unimgr directory" );
    g_free ( unimgr_dir );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    char *filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, UC3_037_MGR800_FILE, NULL );
    ret = unicard_init_sd_file ( filepath, c_uc3_037_mgr800_mzf, UC3_037_MGR800_MZF_SIZE );
    g_free ( filepath );
    if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;

    /* mzfloader.mzq (E18): zavaděč SROM_code pro Quick Disk */
    {
        uint8_t mzq[UC3_037_LOADER_MZQ_MAX];
        uint32_t mzq_size = uc3_037_loader_mzq ( mzq, sizeof ( mzq ) );
        if ( mzq_size == 0 ) return EXIT_FAILURE;
        filepath = g_build_filename ( dirpath, UNICARD_UNIMGR_DIR, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
        ret = unicard_init_sd_file ( filepath, mzq, mzq_size );
        g_free ( filepath );
        if ( EXIT_SUCCESS != ret ) return EXIT_FAILURE;
    }

    return unicard_init_sd_loader_cfg ( dirpath, UC3_037_MGR800_FILE );
}


/**
 * @brief Patří runtime v `{SD}/unicard/` firmwaru 0.37? (R5)
 *
 * Ano, když `/unicard/mzfloader.cfg` existuje a soubor, na který ukazuje,
 * existuje. Cfg i cesta se čtou jako zavaděč karty (`SROM_code`): přes model
 * FatFs karty (velikost písmen a aliasy 8.3 jako na kartě), cesta končí prvním
 * bajtem pod 20h. `mzfloader.mzq` (E18) chybět smí (karta ho nepotřebuje,
 * Quick Disk pak dostane zavaděč z paměti), existuje-li, musí nést zavaděč
 * tohoto modulu (UC3_037_SROM_LOADER_NAME; jiný zavaděč, např. SC3SROM
 * firmwaru 0.26, by Quick Disk zavedl s jiným firmwarem).
 * @param unimgr_dir Cesta k `{SD}/unicard/` (kořen SD je nadřazený adresář).
 * @return 1 ano, 0 ne.
 */
static int uc3_037_runtime_is_mine ( const char *unimgr_dir ) {
    char *sd_root = g_path_get_dirname ( unimgr_dir );
    st_UNICARD_FF vol;
    st_UNICARD_FF_PARAMS par = { UC3_037_MAX_LFN, 852 };
    int ok = 0;
    if ( FR_OK == unicard_ff_mount ( &vol, sd_root, &par, NULL ) ) {
        st_UNICARD_FF_FIL fh;
        memset ( &fh, 0, sizeof ( fh ) );
        if ( FR_OK == unicard_ff_open ( &vol, &fh, "/" UNICARD_UNIMGR_DIR "/" UNICARD_UNIMGR_MZFLOADER_CFG, FA_READ ) ) {
            char path[256];
            uint32_t n = 0;
            if ( FR_OK != unicard_ff_read ( &fh, path, sizeof ( path ) - 1, &n ) ) n = 0;
            unicard_ff_close ( &fh );
            path[n] = 0x00;
            for ( uint32_t i = 0; i < n; i++ ) {
                if ( (uint8_t) path[i] < 0x20 ) {
                    path[i] = 0x00;
                    break;
                }
            }
            st_UNICARD_FF_FILINFO fno;
            memset ( &fno, 0, sizeof ( fno ) );
            if ( path[0] && ( FR_OK == unicard_ff_stat ( &vol, path, &fno ) ) && !( fno.fattrib & UNICARD_FF_AM_DIR ) ) ok = 1;
        }
        unicard_ff_unmount ( &vol );
    }
    g_free ( sd_root );
    if ( ok ) {
        char *mzq = g_build_filename ( unimgr_dir, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
        if ( g_file_test ( mzq, G_FILE_TEST_EXISTS ) && !unicard_runtime_loader_is ( unimgr_dir, UC3_037_SROM_LOADER_NAME ) ) ok = 0;
        g_free ( mzq );
    }
    return ok;
}


/**
 * @brief Verze formátu bloku stavu modulu (první bajt bloku).
 *
 * 3 od E9d (výměna obrazu Quick Disku karty: cesta na kartě, WR5, odpočet),
 * 4 od E9e (Quick Disk karty bez souboru po neúspěšné výměně a jeho médium),
 * 5 od E5b (poslední bajt pomalé cesty repozitáře pro výstup neznámého
 * příkazu, E2-1), 6 od E7b-3 (síť nad vrstvou hostitele: linka, DHCP,
 * časovače, klient TCP s buffery a frontou odesílání, dotazy DNS s čísly
 * dotazů hostitele), 7 od E7b-4 (NET se spojením s relay: model pcb lwIP
 * společný pro TCP a relay, stav WebSocketu a místnosti, port relay, vlastník
 * položky tabulky DNS), 8 od E7b-5 (svazek cloud: - požadavek, rozbor
 * odpovědi, text výpisu a spojení se serverem; v repozitáři fáze CLOUDWAIT,
 * cíl stahování a proud výpisu), 9 od E7b-6 (NTP: text TIMEZONE, server,
 * pokusy, čas pokusu, adresa serveru; vydáno ve 2.0.8), 10 od T1 mutantu
 * unicard-timing (na konci akumulátory čekání karty s_wait_acc).
 * Blok verze 9 (2.0.8) se načte a akumulátory dostanou 0; starší bloky
 * (nevydané) se odmítnou a karta dostane stav po zapnutí.
 */
#define UC3_037_STATE_VERSION   10

/** @brief Nejstarší verze bloku stavu, kterou modul ještě načte (vydaná ve 2.0.8). */
#define UC3_037_STATE_VERSION_MIN   9


/**
 * @brief Uloží stav karty: repozitář, síť, zavaděč SROM, `fd0disabled`, akumulátory čekání karty.
 * @param out Výstup.
 */
static void uc3_037_state_save ( GByteArray *out ) {
    unicard_state_put_u8 ( out, UC3_037_STATE_VERSION );
    uc3_037_repo_state_save ( out );
    uc3_037_net_state_save ( out );
    uc3_037_srom_state_save ( out );
    const int fd0 = g_atomic_int_get ( &s_fd0disabled );
    unicard_state_put_u8 ( out, ( fd0 < 0 ) ? 0xFF : (uint8_t) fd0 );
    for ( unsigned i = 0; i < 4; i++ ) unicard_state_put_u8 ( out, s_wait_acc[i] );
}


/**
 * @brief Stav karty po zapnutí bez zápisu na SD (zavaděč a FDC jako při připojení).
 */
static void uc3_037_power_on_nowrite ( void ) {
    uc3_037_repo_power_on_nowrite ( );
    uc3_037_srom_power_on ( uc3_037_repo_sd_ready ( ) );
    g_atomic_int_set ( &s_fd0disabled, -1 );
    memset ( s_wait_acc, 0, sizeof ( s_wait_acc ) );
}


/**
 * @brief Nastaví stav karty podle bloku (st_UNICARD_FW_DESC.state_load).
 *
 * NULL (karta odpojená, jiný firmware) síť odpojí od vrstvy hostitele.
 * @param data Blok, NULL = stav po zapnutí.
 * @param len Délka.
 * @return 0 obnoveno, 1 obnoveno bez chybějícího souboru nebo adresáře, -1 chybný blok (stav po zapnutí).
 */
static int uc3_037_state_load ( const uint8_t *data, size_t len ) {
    uc3_037_power_on_nowrite ( );
    if ( !data ) {
        uc3_037_net_detach ( );
        return 0;
    }
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, data, len );
    const uint8_t version = unicard_state_get_u8 ( &r );
    if ( ( version < UC3_037_STATE_VERSION_MIN ) || ( version > UC3_037_STATE_VERSION ) ) {
        uc3_037_power_on_nowrite ( );
        return -1;
    }
    int res = uc3_037_repo_state_load ( &r );
    if ( res >= 0 ) {
        uc3_037_net_state_load ( &r );
        uc3_037_srom_state_load ( &r );
        uint8_t fd0 = unicard_state_get_u8 ( &r );
        g_atomic_int_set ( &s_fd0disabled, ( fd0 == 0xFF ) ? -1 : (int) fd0 );
        if ( version >= 10 ) {
            for ( unsigned i = 0; i < 4; i++ ) {
                const uint8_t a = unicard_state_get_u8 ( &r );
                s_wait_acc[i] = ( a < 10 ) ? a : 0;
            }
        }
    }
    if ( res < 0 || r.err ) {
        uc3_037_power_on_nowrite ( );
        return -1;
    }
    return res;
}


/** @brief Soubory runtime, které reinicializace smaže a vytvoří znovu. */
static const char * const g_uc3_037_runtime_files[] = {
    UC3_037_MGR800_FILE,
    UNICARD_UNIMGR_MZFLOADER_MZQ,
    UNICARD_UNIMGR_MZFLOADER_CFG,
    NULL
};


const st_UNICARD_FW_DESC g_unicard_fw_uc3_037 = {
    .id = "uc3-0.37",
    .label = "uc3 (v0.37)",
    .runtime_label = "mgr V2.11b (uc3)",
    .legacy_code = 1,
    .mirror_ports = 1,
    .network_port = 1,
    .card_boot_loader = 1,
    .fdc_hide_empty = 1,
    .available_on = uc3_037_available_on,
    .connect = uc3_037_connect,
    .disconnect = uc3_037_disconnect,
    .reset = uc3_037_mz_reset,
    .write = uc3_037_repo_write,
    .write_ex = uc3_037_repo_write_ex,
    .read = uc3_037_repo_read,
    .port_read = uc3_037_port_read,
    .port_write = uc3_037_srom_port_write,
    .fdc_hide_drive_a = uc3_037_fdc_hide_drive_a,
    .state_save = uc3_037_state_save,
    .state_load = uc3_037_state_load,
    .runtime_install = uc3_037_runtime_install,
    .runtime_is_mine = uc3_037_runtime_is_mine,
    .runtime_files = g_uc3_037_runtime_files,
    .fallback_loader = uc3_037_loader_mzq,
    .qd_wr5b = uc3_037_repo_qd_wr5b,
    .frame = uc3_037_repo_frame,
    .rkey_shell = uc3_037_repo_rkey_shell,
    .port_wait = uc3_037_port_wait,
};
