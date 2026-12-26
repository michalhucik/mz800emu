/* 
 * File:   unicard.c
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 21. června 2018, 16:07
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

/**
 * @file unicard.c
 * @brief Jádro karty Unicard společné všem modulům firmwaru.
 *
 * Nastavení `[UNICARD]` (připojení, firmware, kořen SD, Read-only SD, síť,
 * rezerva místa, spravovaný FDC), volba modulu firmwaru z registru
 * (unicard_fw.h; bez modulu pro stroj je karta nedostupná,
 * unicard_available()), připojení a odpojení karty včetně kontroly
 * běhových souborů na SD, porty 50h až 53h předané modulu, služby
 * hostitele pro moduly (jednotky karty v zařízeních emulátoru: RAM disk,
 * Quick Disk, mechaniky FDD; čas, síť), blok stavu karty pro snapshot
 * a otisk stroje. Chování firmwaru (příkazy UC API) je jen v modulech
 * `fw/<id>/`; tento soubor kód chování mezi moduly nesdílí.
 *
 * Vlákna: stav mění emu vlákno (zásahy z menu přes unicard_request.h,
 * MCP přes dbgapi); text nastavení, který UI čte jako vypůjčené ukazatele,
 * se mění pod device_state_lock().
 */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <glib.h>
#include <glib/gstdio.h>

// Lokalizace
#include "i18n.h"

#include "mzarch/mzarch_config.h"
#include "fs_layer.h"
#include "cfgmain.h"
#include "qdisk/qdisk.h"

#include "ff_result.h"
#include "unicard.h"
#include "libs/mzf/mzf.h"
#include "libs/qd/qd.h"
#include "libs/qd/qd_dir.h"
#include "libs/qd/qd_mzq.h"
#include "replay.h"
#include "replay_media.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "mzarch/mzarch.h"
#include "libs/cpu-z80/z80.h"
#include "hw-generic/devbus/devbus.h"
#include "fdc/fdc.h"
#include "fdc/fdc_fileid.h"
#if CFG_HWEXT_HAVE_RAMDISK
#include "ramdisk/ramdisk.h"
#endif
#include "baseui/baseui.h"
#include "baseui/baseui_filechooser.h"
#include "unicard_request.h"
#include "unicard_net_host.h"
#include "unicard_state.h"
#include "snapshot/snapshot_config.h"
#include "device_request.h"
#include "recent_media/recent_media.h"
#include "main.h"   /* g_sdlapp */
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_paths.h"

st_UNICARD g_unicard;

static CFGELM *g_elm_connected;
static CFGELM *g_elm_sd_root;
static CFGELM *g_elm_readonly;
static CFGELM *g_elm_fw_version;
static CFGELM *g_elm_firmware;
static CFGELM *g_elm_runtime_check_on_connect;
static CFGELM *g_elm_managed_fdc;
static CFGELM *g_elm_qd_auto_change; /**< `[UNICARD] qd_auto_change` (st_UNICARD.qd_auto_change). */
static CFGELM *g_elm_boot_srom; /**< `[UNICARD] boot_srom` (st_UNICARD.boot_srom). */
static CFGELM *g_elm_fdc_hide_empty; /**< `[UNICARD] fdc_hide_empty` (st_UNICARD.fdc_hide_empty). */
/** @brief Háček ROM disku pro `[UNICARD] boot_srom` ze staršího INI (unicard_set_boot_srom_ini_hook()), NULL = žádný. */
static unicard_boot_srom_ini_hook_t s_boot_srom_ini_hook;
static CFGELM *g_elm_net_cable; /**< `[UNICARD] net_cable` (st_UNICARD.net_cable). */
static CFGELM *g_elm_net_allow_loopback; /**< `[UNICARD] net_allow_loopback` (st_UNICARD.net_allow_loopback), jen migrace. */
static CFGELM *g_elm_net_profile; /**< `[UNICARD] net_profile` (text, profil sítě). */
static CFGELM *g_elm_net_allow; /**< `[UNICARD] net_allow` (text, povolená pravidla). */
static CFGELM *g_elm_net_deny; /**< `[UNICARD] net_deny` (text, zakázaná pravidla). */
static CFGELM *g_elm_sd_min_free_mb; /**< `[UNICARD] sd_min_free_mb` (st_UNICARD.sd_min_free_mb). */

/** @brief Chyba pravidel sítě z INI při startu (síť vypnutá), NULL = žádná; vlastní g_free. */
static char *s_net_rules_error = NULL;

static void unicard_net_rules_load ( void );

/**
 * @brief Prvek INI virtuálního serveru DHCP (`[UNICARD] net_dhcp_*`) s výchozí hodnotou.
 *
 * Pořadí odpovídá položkám st_UNICARD_NET_DHCP (ip, netmask, gateway, dns, dns2).
 */
typedef struct st_UNICARD_DHCP_KEY {
    const char *name;   /**< Jméno prvku INI. */
    const char *def;    /**< Výchozí hodnota (text adresy IPv4). */
    CFGELM *elm;        /**< Zaregistrovaný prvek (TEXT). */
} st_UNICARD_DHCP_KEY;

/** @brief Počet prvků `net_dhcp_*`. */
#define UNICARD_DHCP_KEYS 5

/**
 * @brief Prvky `net_dhcp_*`: síť 192.168.1.0/24 jako výchozí
 *        statická adresa karty, adresa .100 mimo její statickou adresu i bránu.
 */
static st_UNICARD_DHCP_KEY s_dhcp_keys[UNICARD_DHCP_KEYS] = {
    { "net_dhcp_ip", "192.168.1.100", NULL },
    { "net_dhcp_netmask", "255.255.255.0", NULL },
    { "net_dhcp_gateway", "192.168.1.1", NULL },
    { "net_dhcp_dns", "192.168.1.1", NULL },
    { "net_dhcp_dns2", "0.0.0.0", NULL },
};

/** @brief 1 = unicard_get_net_dhcp() vrací s_dhcp_override místo INI (přehrávání vstupů). */
static int s_dhcp_override_on = 0;
/** @brief Nastavení DHCP ze záznamu vstupů (unicard_set_net_dhcp_override()). */
static st_UNICARD_NET_DHCP s_dhcp_override;

/**
 * @brief Kořen SD karty převedený vůči cfg_dir (vrací ho
 *        unicard_get_sd_root_dirpath()).
 *
 * Prvek INI `sd_root` drží hodnotu tak, jak ji zadal uživatel (výchozí
 * relativní `SD-<platforma>`); relativní cesta se převádí vůči
 * konfiguračnímu adresáři (sdlapp_paths_resolve_cfg(), jako záloha RAM
 * disku a obrazy IDE8), absolutní zůstává. Přepočítá se jen
 * v unicard_sd_root_update() (inicializace a změna kořene), takže
 * ukazatel vrácený getterem platí do další změny kořene.
 *
 * Vlastnictví: modul (g_free v unicard_sd_root_update() a unicard_exit()).
 * Invariant po unicard_init(): ne NULL, ne prázdný.
 */
static char *s_sd_root_resolved = NULL;


/**
 * @brief Přepočítá s_sd_root_resolved z prvku INI `sd_root`.
 *
 * Prázdnou hodnotu nejdřív nahradí výchozím UNICARD_DEFAULT_SD_ROOT
 * (prázdná cesta by se převedla na samotný cfg_dir).
 *
 * @pre Prvek g_elm_sd_root je zaregistrovaný; emu vlákno nebo
 *      inicializace (UI vlákno getter jen čte).
 * @post s_sd_root_resolved je nově alokovaná neprázdná cesta; předchozí
 *       hodnota je uvolněná.
 */
static void unicard_sd_root_update ( void ) {
    const char *sd_root = cfgelement_get_text_value ( g_elm_sd_root );
    if ( ( !sd_root ) || ( sd_root[0] == 0x00 ) ) {
        cfgelement_set_text_value ( g_elm_sd_root, UNICARD_DEFAULT_SD_ROOT );
        sd_root = cfgelement_get_text_value ( g_elm_sd_root );
    };
    char *resolved = sdlapp_paths_resolve_cfg ( g_sdlapp->paths, sd_root );
    g_free ( s_sd_root_resolved );
    s_sd_root_resolved = resolved;
}

/**
 * @brief Vrátí instanci FDC, kterou Unicard API spravuje, nebo NULL.
 *
 * Mapuje g_unicard.managed_fdc na ukazatel do pole g_fdc. NONE vrací
 * NULL (Unicard FDD příkazy se nepropagují do žádného řadiče).
 *
 * @return ukazatel na st_FDC, nebo NULL pokud managed_fdc == NONE.
 */
static st_FDC *unicard_managed_fdc_instance ( void ) {
    switch ( g_unicard.managed_fdc ) {
        case UNICARD_MANAGED_FDC_FDC0: return &g_fdc[FDC0];
        case UNICARD_MANAGED_FDC_FDC1: return &g_fdc[FDC1];
        default:                       return NULL;
    }
}

const char* unicard_managed_fdc_dsk_filepath ( int drive_id ) {
    st_FDC *managed_fdc = unicard_managed_fdc_instance ( );
    return managed_fdc ? fdc_get_dsk_filepath ( managed_fdc, drive_id ) : NULL;
}


int g_unicard_runtime_mismatch_pending = 0;
int g_unicard_runtime_mismatch_state = UNICARD_RUNTIME_CHECK_NO_DIR;
const st_UNICARD_FW_DESC *g_unicard_runtime_mismatch_detected = NULL;

/** @brief Počet žádostí o reset stroje z karty (unicard_machine_reset_request()). */
static unsigned s_unicard_machine_reset_requests = 0;


void unicard_machine_reset_request ( void ) {
    s_unicard_machine_reset_requests++;
    mzarch_main_hw_reset_request ( );
}


unsigned unicard_machine_reset_request_count ( void ) {
    return s_unicard_machine_reset_requests;
}

/**
 * @brief Hodnota INI klíče `fw_version` (starý kód popisovače firmwaru).
 *
 * Váže se na prvek INI (propagate i save); drží se v souladu
 * s g_unicard.fw (unicard_set_fw()).
 */
static int s_fw_ini_code = 0;

/** @brief 1 = emulátor končí (unicard_exit()): moduly nevracejí zařízení do nastavení uživatele. */
static int s_unicard_exiting = 0;

/**
 * @brief Obraz RAM disku karty, který karta naposledy odmítla připojit kvůli druhému zapisovateli (E25c K2).
 *
 * NULL = žádné odmítnutí. Nastaví unicard_host_ramdisk_attach() při kolizi,
 * zruší ho každé další připojení nebo odpojení obrazu, zapnutí i vypnutí
 * karty a načtení snapshotu (unicard_ramdisk_refused_clear()). Mění se jen v emu vlákně pod device_state_lock(); vlastní ho
 * tento modul (g_free).
 */
static char *s_ramdisk_refused = NULL;


/**
 * @brief Nastaví nebo zruší záznam o odmítnutém obrazu RAM disku karty.
 * @param path Cesta odmítnutého obrazu (zkopíruje se), NULL = zrušit.
 * @pre Emu vlákno pod device_state_lock().
 */
static void unicard_ramdisk_refused_set ( const char *path ) {
    g_free ( s_ramdisk_refused );
    s_ramdisk_refused = path ? g_strdup ( path ) : NULL;
}


const char *unicard_ramdisk_refused_path ( void ) {
    return s_ramdisk_refused;
}


void unicard_ramdisk_refused_clear ( void ) {
    unicard_ramdisk_refused_set ( NULL );
}

/* Vnitřní flag - když je true, příští volání unicard_set_connected
 * přeskočí runtime check. Pousivá se po "Continue" volbě v mismatch
 * dialogu, aby user mohl projet připojení s vědomě mismatchnutým SD
 * obsahem bez okamžitého znovuotevření dialogu. Resetuje se na 0
 * uvnitř funkce po prvním použití (one-shot). */
static int s_unicard_bypass_runtime_check = 0;

void unicard_bypass_runtime_check_once ( void ) {
    s_unicard_bypass_runtime_check = 1;
}

/* Per-session counter pro potlačení opakovaných R/O warningů. */
static int g_unicard_ro_warned = 0;

/* Forward declarations interních helperů. */


char* unicard_get_sd_root_dirpath ( void ) {
    if ( !s_sd_root_resolved ) unicard_sd_root_update ( );
    return s_sd_root_resolved;
}


void unicard_set_sd_root_dirpath ( char *sd_root ) {
    if ( ( !sd_root ) || ( sd_root[0] == 0x00 ) ) return;
    cfgelement_set_text_value ( g_elm_sd_root, sd_root );
    unicard_sd_root_update ( );
    char *sd_root_locale = baseui_tools_file_name_locale_from_utf8 ( s_sd_root_resolved );
    printf ( "Unicard: new SD root is '%s'\n", sd_root_locale );
    g_free ( sd_root_locale );
}


const st_UNICARD_FW_DESC* unicard_get_fw ( void ) {
    return g_unicard.fw;
}


int unicard_available ( void ) {
    return ( g_unicard.fw != NULL ) ? 1 : 0;
}


/**
 * @brief Firmware pro start podle INI, jinak výchozí pro stroj.
 *
 * Přednost má klíč `firmware` (identifikátor z registru). Prázdný nebo
 * neznámý klíč (starší INI) -> starý kód z klíče `fw_version`. Firmware,
 * který na stroji neexistuje (např. uc1 z INI jiného stroje), se nahradí
 * výchozím firmwarem stroje.
 *
 * @param ini_id Hodnota INI `firmware` (může být NULL nebo "").
 * @param ini_code Hodnota INI `fw_version` (starý kód popisovače).
 * @return Popisovač dostupný na stroji.
 */
static const st_UNICARD_FW_DESC* unicard_fw_from_ini ( const char *ini_id, int ini_code ) {
    const st_UNICARD_FW_DESC *fw = NULL;
    if ( ( ini_id != NULL ) && ( ini_id[0] != 0x00 ) ) {
        fw = unicard_fw_find ( ini_id );
        if ( fw == NULL ) {
            printf ( "WARNING: Unicard firmware '%s' from INI is not known; using fw_version\n", ini_id );
        };
    };
    if ( fw == NULL ) fw = unicard_fw_find_legacy ( ini_code );
    if ( ( fw == NULL ) || !fw->available_on ( g_mzarch_platform_numeric ) ) {
        fw = unicard_fw_default_for ( g_mzarch_platform_numeric );
    };
    return fw;
}


/** @brief Dopředná deklarace (definice u převzetí Quick Disku kartou). */
static int unicard_qd_user_save_before_take ( void );
/** @brief Dopředná deklarace (definice u vlastnictví mechanik FDD). */
static int unicard_card_fdc_save_all ( void );
/** @brief Dopředná deklarace (definice u převzetí Quick Disku kartou). */
static int s_unicard_refused_unsaved;
/** @brief Dopředná deklarace (definice u unicard_set_connected()). */
static void unicard_set_connected_core ( en_UNICARD_CONNECTION conn );


/**
 * @brief Kontrola před vypnutím a novým zapnutím karty (změna firmwaru nebo kořene SD, rc-save2 F3).
 *
 * Vypnutí zavře obrazy karty v mechanikách FDD, nové zapnutí s firmwarem
 * @p fw, který zavádí přes Quick Disk, převezme Quick Disk uživatele.
 * Změny obou se uloží předem, aby se karta nevypnula a pak nezůstala
 * vypnutá (nebo nepřevzala Quick Disk jen napůl).
 * Převzetí Quick Disku podle `qd.cfg` firmwarem se zavaděčem SROM se tu
 * nekontroluje: je to samostatný krok po zapnutí (unicard_host_qd_attach()),
 * jehož odmítnutí zapnutí nezastaví (unicard_set_connected(), revize R1).
 * @param fw Firmware po novém zapnutí (nesmí být NULL).
 * @return 1 = smí se pokračovat, 0 = některé médium má změny, které nejde
 *         uložit (`s_unicard_refused_unsaved` 1, nic se nezměnilo).
 * @pre Emu vlákno; karta připojená.
 */
static int unicard_reconnect_save_before_release ( const st_UNICARD_FW_DESC *fw ) {
    if ( unicard_card_fdc_save_all ( )
         && ( ( fw->card_boot_loader && g_unicard.boot_srom ) || unicard_qd_user_save_before_take ( ) ) ) return 1;
    s_unicard_refused_unsaved = 1;
    return 0;
}


/**
 * @brief Změna firmwaru bez úklidu souhlasu se zahozením (unicard_set_fw()).
 * @param fw Firmware (NULL = nic).
 * @pre Emu vlákno; `s_unicard_refused_unsaved` vynulovaný volajícím.
 */
static void unicard_set_fw_core ( const st_UNICARD_FW_DESC *fw ) {
    if ( fw == NULL ) return;
    /* Firmware, který pro stroj neexistuje, se nevolí. */
    if ( !fw->available_on ( g_mzarch_platform_numeric ) ) {
        printf ( "WARNING: Unicard FW %s is not available on MZ-%d; ignoring request\n",
                 fw->label, g_mzarch_platform_numeric );
        return;
    }
    if ( fw == g_unicard.fw ) return;

    /* Force disconnect + reconnect když je Unicard aktivní - chování
     * repozitáře závisí na firmwaru, klient by viděl nekonzistentní stav
     * (otevřené file handles, pending příkaz). */
    int was_connected = UNICARD_TEST_IS_CONNECTED;
    if ( was_connected ) {
        /* vypnutí a nové zapnutí nesmí uvolnit médium se změnami, které
         * nejde uložit; jinak firmware zůstává (rc-save2 F3) */
        if ( !unicard_reconnect_save_before_release ( fw ) ) return;
        unicard_set_connected_core ( UNICARD_CONNECTION_DISCONNECTED );
        if ( UNICARD_TEST_IS_CONNECTED ) return;
    }

    g_unicard.fw = fw;
    cfgelement_set_text_value ( g_elm_firmware, (char*) fw->id );
    if ( fw->legacy_code >= 0 ) {
        s_fw_ini_code = fw->legacy_code;
        cfgelement_set_bool_value ( g_elm_fw_version, fw->legacy_code );
    };
    printf ( "INFO: Unicard simulated firmware version set to %s\n", fw->label );

    if ( was_connected ) {
        unicard_set_connected_core ( UNICARD_CONNECTION_CONNECTED );
    }
}


void unicard_set_fw ( const st_UNICARD_FW_DESC *fw ) {
    s_unicard_refused_unsaved = 0;
    unicard_set_fw_core ( fw );
    /* souhlas se zahozením jen pro médium, které se opravdu zavřelo (revize R3) */
    ( void ) media_unsaved_discard_keep_unreleased ( );
}


int unicard_get_runtime_check_on_connect ( void ) {
    return g_unicard.runtime_check_on_connect;
}


uint32_t unicard_make_mzq_from_mzf ( const uint8_t *mzf_data, uint32_t mzf_size,
                                       uint8_t *out_buff, uint32_t out_buff_size ) {
    if ( !mzf_data || !out_buff ) return 0;
    if ( mzf_size < MZF_HEADER_SIZE ) {
        fprintf ( stderr, "%s():%d - MZF too small (%u B, need >= %u)\n",
                  __func__, __LINE__, mzf_size, (unsigned) MZF_HEADER_SIZE );
        return 0;
    }

    /* Tělo má délku větší z deklarované velikosti a skutečných dat MZF:
     * klient čte tolik bajtů, kolik říká hlavička (u SROM MZF s pracovní
     * oblastí za daty doplníme nulami); delší data nezkracujeme. Velikost
     * v hlavičce zůstává z MZF. */
    st_MZF_HEADER mzfhdr;
    memcpy ( &mzfhdr, mzf_data, sizeof ( mzfhdr ) );
    mzf_header_swap_endianity ( &mzfhdr );
    uint32_t actual_body = mzf_size - MZF_HEADER_SIZE;
    uint32_t body_size = ( mzfhdr.fsize > actual_body ) ? mzfhdr.fsize : actual_body;

    if ( body_size > 0xFFFF ) {
        fprintf ( stderr, "%s():%d - MZF body too large (%u B, max 65535)\n",
                  __func__, __LINE__, body_size );
        return 0;
    }
    /* blok s počtem 8 B (00 16 16 A5, počet, "CRC"), hlavička 10 + 64 B, tělo 10 B + data */
    uint32_t mzq_size = 8 + ( QD_DIR_MZQ_BLOCK_OVERHEAD + QD_HEADER_SIZE ) + ( QD_DIR_MZQ_BLOCK_OVERHEAD + body_size );
    if ( out_buff_size < mzq_size ) {
        fprintf ( stderr, "%s():%d - output buffer too small (%u B, need %u)\n",
                  __func__, __LINE__, out_buff_size, mzq_size );
        return 0;
    }

    /* hlavička souboru QD (64 B) z hlavičky MZF knihovnou qd: typ a jméno
     * 17 B beze změny, bajty 12h a 13h nuly, prvních 38 B komentáře */
    st_QD_FILE_HEADER hdr;
    uint8_t hdr64[QD_HEADER_SIZE];
    qd_file_header_from_mzf ( &mzfhdr, QD_CONV_PLAIN, &hdr );
    qd_file_header_encode ( &hdr, hdr64 );

    /* tělo doplněné nulami na body_size */
    uint8_t *body = NULL;
    if ( body_size ) {
        body = (uint8_t*) calloc ( 1, body_size );
        if ( !body ) return 0;
        memcpy ( body, &mzf_data[MZF_HEADER_SIZE], actual_body );
    }

    /* blok s počtem 2, hlavička, tělo; konec bloků je text "CRC" jako v každém MZQ */
    st_QD_WRITER w;
    st_QD_IMAGE img = { QD_FORMAT_UNKNOWN, NULL, 0 };
    en_QD_ERROR err = qd_writer_begin ( &w, QD_FORMAT_MZQ, 0 );
    if ( err == QD_OK ) {
        qd_writer_count ( &w, QD_MARKER, 2 );
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_HEADER, hdr64, QD_HEADER_SIZE );
        qd_writer_block ( &w, QD_MARKER, QD_FLAG_BODY, body, body_size );
        err = qd_writer_finish ( &w, 0, &img );
    }
    free ( body );
    if ( ( err != QD_OK ) || ( img.size != mzq_size ) ) {
        fprintf ( stderr, "%s():%d - MZQ build failed: %s\n", __func__, __LINE__, qd_error_string ( err ) );
        qd_image_free ( &img );
        return 0;
    }
    memcpy ( out_buff, img.data, mzq_size );
    qd_image_free ( &img );
    return mzq_size;
}


uint32_t unicard_build_fallback_mzq ( uint8_t *out_buff, uint32_t out_buff_size ) {
    /* Náhradní zavaděč má jen firmware, který ho v popisovači nabízí;
     * jinak vracíme 0 a volající skončí klasickou chybou (mzfloader.mzq chybí). */
    if ( ( g_unicard.fw == NULL ) || ( g_unicard.fw->fallback_loader == NULL ) ) return 0;
    return g_unicard.fw->fallback_loader ( out_buff, out_buff_size );
}


void unicard_set_runtime_check_on_connect ( int enabled ) {
    int normalized = ( enabled ) ? 1 : 0;
    if ( normalized == g_unicard.runtime_check_on_connect ) return;
    g_unicard.runtime_check_on_connect = normalized;
    cfgelement_set_bool_value ( g_elm_runtime_check_on_connect, normalized );
}


int unicard_init_sd_dir ( const char *dirpath, const char *description ) {

    char *dirpath_locale = baseui_tools_file_name_locale_from_utf8 ( dirpath );

    if ( !g_file_test ( dirpath, G_FILE_TEST_EXISTS ) ) {
        printf ( "%s: '%s'\n", description, dirpath_locale );
        if ( -1 == g_mkdir_with_parents ( dirpath, UNICARD_DEFAULT_DIR_MODE ) ) {
            fprintf ( stderr, "%s():%d - Can't create directory '%s'\n", __func__, __LINE__, dirpath_locale );
            g_free ( dirpath_locale );
            return EXIT_FAILURE;
        };
    };

    if ( !g_file_test ( dirpath, G_FILE_TEST_IS_DIR ) ) {
        fprintf ( stderr, "%s():%d - This is not a directory '%s'\n", __func__, __LINE__, dirpath_locale );
        g_free ( dirpath_locale );
        return EXIT_FAILURE;
    };

    g_free ( dirpath_locale );
    return EXIT_SUCCESS;
}


int unicard_init_sd_file ( const char *filepath, const uint8_t *src, uint32_t size ) {

    if ( !g_file_test ( filepath, G_FILE_TEST_EXISTS ) ) {
        char *filepath_locale = baseui_tools_file_name_locale_from_utf8 ( filepath );
        printf ( "Unicard - create file: '%s'\n", filepath_locale );
        FILE *fh = g_fopen ( filepath, "wb" );
        if ( !fh ) {
            fprintf ( stderr, "%s():%d - Can't create file '%s'\n", __func__, __LINE__, filepath_locale );
            g_free ( filepath_locale );
            return EXIT_FAILURE;
        };

        uint32_t write_len = 0;
        int ret = fs_layer_fwrite ( &fh, (uint8_t*) src, size, &write_len );
        /* data z vyrovnávací paměti CRT jdou na disk až při zavření (plný disk) */
        const bool closed = ( fclose ( fh ) == 0 );
        if ( ( ret != FS_LAYER_FR_OK ) || ( write_len != size ) || !closed ) {
            fprintf ( stderr, "%s():%d - Can't write file '%s'\n", __func__, __LINE__, filepath_locale );
            g_free ( filepath_locale );
            return EXIT_FAILURE;
        };

        g_free ( filepath_locale );
    };

    return EXIT_SUCCESS;
}


int unicard_init_sd_loader_cfg ( const char *sd_root, const char *mgr_name ) {
    char *filepath = g_build_filename ( sd_root, UNICARD_UNIMGR_DIR, UNICARD_UNIMGR_MZFLOADER_CFG, NULL );

    uint32_t len = 1 + strlen ( UNICARD_UNIMGR_DIR ) + 1 + strlen ( mgr_name ) + 2;
    char *buff = (char*) baseui_tools_mem_alloc0 ( len );
    snprintf ( buff, len, "/%s/%s%c", UNICARD_UNIMGR_DIR, mgr_name, 0x0d );

    int ret = unicard_init_sd_file ( filepath, (uint8_t*) buff, len - 1 );
    baseui_tools_mem_free ( buff );
    baseui_tools_mem_free ( filepath );
    return ( EXIT_SUCCESS == ret ) ? EXIT_SUCCESS : EXIT_FAILURE;
}


int unicard_reinit_sd_runtime ( void ) {
    /* Manuální reinicializace runtime souborů v {SD}/unicard/ - vytvoří
     * případné chybějící soubory runtime aktuálního firmwaru. Existující
     * soubory zůstávají nedotčené (unicard_init_sd_file overwrite nedělá,
     * jen create). Vyžaduje aby Unicard byl connected (= máme platný SD
     * root path). */
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return EXIT_FAILURE;
    char *path = unicard_get_sd_root_dirpath ( );
    if ( !path || !*path ) return EXIT_FAILURE;
    return g_unicard.fw->runtime_install ( path );
}


int unicard_runtime_cfg_points_to ( const char *unimgr_dir, const char *mgr_name ) {
    char *cfg_path = g_build_filename ( unimgr_dir, UNICARD_UNIMGR_MZFLOADER_CFG, NULL );
    int match = 0;

    FILE *fp = baseui_tools_file_open ( cfg_path, "rb" );
    if ( fp ) {
        char buff[128];
        size_t n = fread ( buff, 1, sizeof ( buff ) - 1, fp );
        fclose ( fp );
        buff[n] = 0;

        /* Truncate na první 0x0d (firmware-level terminator). Zachová
         * případný NUL byte/binary garbage po 0x0d v patologických
         * souborech jako "ne-match" pro strcmp dole. */
        for ( size_t i = 0; i < n; i++ ) {
            if ( buff[i] == 0x0d ) { buff[i] = 0; break; }
        }

        char expected[64];
        snprintf ( expected, sizeof ( expected ), "/%s/%s", UNICARD_UNIMGR_DIR, mgr_name );
        match = ( 0 == strcmp ( buff, expected ) ) ? 1 : 0;
    }
    g_free ( cfg_path );
    return match;
}


int unicard_runtime_loader_is ( const char *unimgr_dir, const char *loader_name ) {
    char *mzfloader_path = g_build_filename ( unimgr_dir, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
    int match = 0;

    /* Jméno prvního souboru obrazu podle knihovny qd: obraz rozebraný
     * jako MZQ, první položka výpisu, jméno nejvýš 16 znaků do první 0Dh
     * nebo 00h. Zavaděč je jediný soubor obrazu; soubor větší než
     * největší MZQ zavaděčem není. */
    gchar *data = NULL;
    gsize len = 0;
    if ( g_file_get_contents ( mzfloader_path, &data, &len, NULL ) && ( len <= QD_MZQ_MAX_SIZE ) ) {
        st_QD_IMAGE img;
        st_QD_DIR dir;
        if ( QD_OK == qd_image_from_buffer ( &img, QD_FORMAT_MZQ, (const uint8_t*) data, (uint32_t) len ) ) {
            if ( ( QD_OK == qd_dir_open ( &img, &dir ) ) && ( dir.n_entries > 0 ) ) {
                const uint8_t *fn = dir.entries[0].hdr.fname;
                size_t n = 0;
                while ( ( n < 16 ) && ( fn[n] != 0x0d ) && ( fn[n] != 0x00 ) ) n++;
                match = ( ( strlen ( loader_name ) == n ) && ( 0 == memcmp ( fn, loader_name, n ) ) ) ? 1 : 0;
            }
            qd_dir_close ( &dir );
            qd_image_free ( &img );
        }
    }
    g_free ( data );
    g_free ( mzfloader_path );
    return match;
}


en_UNICARD_RUNTIME_CHECK unicard_detect_runtime_fw ( const st_UNICARD_FW_DESC **detected ) {
    if ( detected ) *detected = NULL;

    char *sd_root = unicard_get_sd_root_dirpath ( );
    if ( !sd_root || !*sd_root ) return UNICARD_RUNTIME_CHECK_NO_DIR;

    char *unimgr_dir = g_build_filename ( sd_root, UNICARD_UNIMGR_DIR, NULL );
    if ( !g_file_test ( unimgr_dir, G_FILE_TEST_IS_DIR ) ) {
        g_free ( unimgr_dir );
        return UNICARD_RUNTIME_CHECK_NO_DIR;
    }

    /* Každý firmware dostupný na stroji posoudí, zda je runtime celý
     * jeho (manažer, zavaděč a konfigurace zavaděče přítomné a vzájemně
     * konzistentní). První, kdo runtime pozná, vyhrává; registr je
     * sestavený tak, aby se runtime firmwarů nepřekrývaly. */
    const st_UNICARD_FW_DESC *found = NULL;
    for ( int i = 0; i < unicard_fw_count ( ); i++ ) {
        const st_UNICARD_FW_DESC *fw = unicard_fw_get ( i );
        if ( !fw->available_on ( g_mzarch_platform_numeric ) ) continue;
        if ( fw->runtime_is_mine ( unimgr_dir ) ) {
            found = fw;
            break;
        }
    }
    g_free ( unimgr_dir );

    if ( found == NULL ) {
        fprintf ( stderr,
            "Unicard runtime check: incomplete or inconsistent install - "
            "no known firmware recognizes '{SD}/%s/'\n", UNICARD_UNIMGR_DIR );
        return UNICARD_RUNTIME_CHECK_UNKNOWN;
    }

    if ( detected ) *detected = found;
    return UNICARD_RUNTIME_CHECK_DETECTED;
}


int unicard_reinit_sd_for_fw ( const st_UNICARD_FW_DESC *fw ) {
    /* Smaže soubory runtime všech firmwarů v registru (všechny varianty
     * manažeru, mzfloader.cfg, mzfloader.mzq) v {SD}/unicard/, pak
     * nainstaluje runtime požadovaného firmwaru.
     *
     * Důvod mazání: unicard_init_sd_file neoverwrituje, takže pokud zůstal
     * starý / poškozený soubor, runtime checker by ho znovu detekoval jako
     * broken; mzfloader.cfg navíc ukazuje na konkrétní manažer. Reinit
     * je proto destruktivní pro runtime soubory, které Unicard generuje sám. */
    if ( fw == NULL ) return EXIT_FAILURE;
    char *sd_root = unicard_get_sd_root_dirpath ( );
    if ( !sd_root || !*sd_root ) return EXIT_FAILURE;

    for ( int i = 0; i < unicard_fw_count ( ); i++ ) {
        const char * const *files = unicard_fw_get ( i )->runtime_files;
        for ( int j = 0; files[j] != NULL; j++ ) {
            char *path = g_build_filename ( sd_root, UNICARD_UNIMGR_DIR, files[j], NULL );
            if ( g_file_test ( path, G_FILE_TEST_IS_REGULAR ) ) {
                if ( g_unlink ( path ) != 0 ) {
                    fprintf ( stderr,
                        "WARNING: Unicard reinit: failed to remove '%s'\n", files[j] );
                    /* pokračujeme - lepší než vrátit fail */
                }
            }
            g_free ( path );
        }
    }

    return fw->runtime_install ( sd_root );
}


int unicard_reinit_sd_for_current_fw ( void ) {
    return unicard_reinit_sd_for_fw ( g_unicard.fw );
}



char* unicard_get_mzfloader_image_filepath ( void ) {
    if ( unicard_qd_loader_available ( ) ) {
        return g_build_filename ( unicard_get_sd_root_dirpath ( ), UNICARD_UNIMGR_DIR, UNICARD_UNIMGR_MZFLOADER_MZQ, NULL );
    };
    return (char*) baseui_tools_mem_alloc0 ( 1 );
}


/**
 * @brief Zavádí se manažer připojené karty přes Quick Disk (ne zavaděčem SROM)?
 *
 * Ano u firmwaru bez zavaděče SROM (st_UNICARD_FW_DESC.card_boot_loader 0)
 * a u firmwaru se zavaděčem SROM, který do příštího resetu MZ neplatí
 * (st_UNICARD.boot_srom_active 0, E18). Pak je Quick Disk po připojení na
 * zavaděči Unicard a obraz Quick Disku karty se vkládá do mechaniky typu
 * UNICARD; jinak Quick Disk zůstává mechanikou uživatele.
 * @return 1 ano, 0 ne (zavaděč SROM).
 * @pre g_unicard.fw != NULL.
 */
static int unicard_qd_loader_mode ( void ) {
    return ( !g_unicard.fw->card_boot_loader || !g_unicard.boot_srom_active ) ? 1 : 0;
}


/** @brief Dopředná deklarace (definice u vlastnictví mechanik FDD). */
static void unicard_host_fdc_release_all ( void );


/**
 * @brief 1 = karta naposledy odmítla změnu kvůli neuložitelným změnám média (unicard_take_refused_unsaved()).
 *
 * Nastavují ho jen kontroly, které zásah odmítnou dřív, než se cokoliv
 * změní: unicard_set_connected() (zapnutí s převzetím Quick Disku, vypnutí)
 * a unicard_reconnect_save_before_release() (změna firmwaru a kořene SD).
 * MOUNT firmwaru, reset MZ ani převzetí obrazu `qd.cfg` ho nenastavují
 * (svůj výsledek hlásí jinak, revize R2). Smaže ho
 * unicard_take_refused_unsaved() a začátek unicard_set_connected(),
 * unicard_set_fw() a unicard_apply_sd_root() (i při zásahu beze změny).
 * Mění se jen v emu vlákně.
 */
static int s_unicard_refused_unsaved = 0;


int unicard_take_refused_unsaved ( void ) {
    const int r = s_unicard_refused_unsaved;
    s_unicard_refused_unsaved = 0;
    return r;
}


/**
 * @brief Uloží změny obrazu Quick Disku uživatele, než ho karta převezme (rc-save2 F3).
 *
 * Převzetí kartou (qdisk_activate_unicard_boot_loader()) obraz uživatele
 * zavře. Dřív (i 2.0.7) se zavřel bez kontroly a změny, které nešlo uložit,
 * se ztratily. Týká se jen obrazu MZ-1F11 (typ IMAGE) ze souboru; zavaděč
 * a obraz karty jsou DIRECT nebo DISCARD a obraz přehrávání vstupů
 * (`replay_image`) do souboru nepatří.
 * @return 1 = karta smí Quick Disk převzít (změny uložené, zahozené se
 *         souhlasem nebo žádné), 0 = změny nejde uložit (obraz zůstává,
 *         řádek na stderr; odmítnutí zásahu nastaví volající).
 * @pre Emu vlákno.
 */
static int unicard_qd_user_save_before_take ( void ) {
    if ( !QDISK_TEST_CONNECTED || !QDISK_TEST_TYPE_IMAGE ) return 1;
    if ( !g_qdisk.handler_valid || g_qdisk.replay_image ) return 1;
    if ( qdisk_save_before_release ( ) ) return 1;
    fprintf ( stderr, "Unicard: the card did not take over the Quick Disk: the disk in the drive has changes that cannot be saved\n" );
    return 0;
}


/**
 * @brief 1 = převzetí Quick Disku kartou (unicard_qd_card_take()) se odmítlo od posledního vynulování.
 *
 * Nuluje a čte unicard_set_connected() kolem zapnutí firmwaru: obraz
 * `qd.cfg` firmwaru se zavaděčem SROM se vkládá až během zapnutí
 * (unicard_host_qd_attach()); jeho odmítnutí zapnutí nezastaví, jen se
 * ohlásí (revize R1). Mění se jen v emu vlákně.
 */
static int s_qd_take_refused = 0;


/**
 * @brief Volba Quick Disku uživatele z doby, kdy mechaniku převzala karta (E24 F6).
 *
 * Karta bere Quick Disk (typ UNICARD: zavaděč nebo obraz karty) jen pro
 * běh; INI a po odchodu karty i mechanika mají volbu uživatele (připojení
 * a typ), ne IMAGE/1 ani UNICARD/1. Invariant: `valid` 1 jen od převzetí
 * kartou (unicard_qd_card_take(), po snapshotu, který kartu připojil,
 * unicard_after_snapshot_load(), E25 N13) do vrácení (unicard_qdisk_leave_boot_loader())
 * nebo do příštího zapnutí karty (unicard_set_connected(), i po odpojení
 * snapshotem, E24b).
 */
static struct {
    int valid;              /**< 1 = karta Quick Disk převzala a volba uživatele je uložená. */
    unsigned type;          /**< `g_qdisk.type` uživatele (QDISK_TYPE_*). */
    unsigned connected;     /**< `g_qdisk.connected` uživatele. */
} s_qd_user;

/**
 * @brief 1 = uživatel vzal Quick Disk kartě (unicard_qd_user_took()); platí do zapnutí nebo vypnutí karty.
 */
static int s_qd_user_took;


/**
 * @brief Má obraz, který do Quick Disku vloží karta, dostat ochranu po přehrání záznamu?
 *
 * Kartu řídí program, ne uživatel: ochrana mechaniky platí dál, i když
 * program obraz mezitím vysunul. Obraz, který uživatel sám odemkl, ji nevrací.
 * @return 1 = ano (volající po vložení zavolá qdisk_set_replay_protect()), 0 = ne.
 * @pre Emu vlákno; volá se před zavřením dosavadního obrazu.
 */
static int unicard_qd_replay_protect ( void ) {
    if ( qdisk_replay_protected ( ) ) return 1;
    return ( !( g_qdisk.status & QDSTS_IMG_READY ) && replay_media_protect_wanted ( ) ) ? 1 : 0;
}


/**
 * @brief Karta převezme Quick Disk (typ UNICARD), volba uživatele zůstane v INI.
 *
 * Při prvním převzetí uloží připojení a typ uživatele a připne je do INI
 * (snapshot_config_pin_ini_value(): do INI jde volba uživatele, dokud ji
 * uživatel sám nezmění). Když karta mechaniku už převzala, ale uživatel ji
 * mezitím přepnul sám (mechanika není připojená typu UNICARD), platí jeho
 * nová volba a uloží se znovu (E24b G3: přepnutí boot_srom resetem bere
 * Quick Disk i bez hodnocení zásahu ve větvi SROM). Mechaniku přepne na
 * zavaděč karty (qdisk_activate_unicard_boot_loader(): obraz karty, jinak
 * zavaděč); od té chvíle patří kartě (`s_qd_user_took` 0).
 *
 * Obraz uživatele se změnami, které nejde uložit, karta nepřevezme
 * (unicard_qd_user_save_before_take(); dřív se zavřel bez kontroly):
 * mechanika i volba uživatele zůstanou beze změny. Ochrana po přehrání
 * záznamu přechází na obraz karty (unicard_qd_replay_protect()).
 * @return 1 = převzato, 0 = odmítnuto kvůli neuložitelným změnám.
 * @pre Emu vlákno nebo inicializace; připojená karta.
 */
static int unicard_qd_card_take ( void ) {
    if ( !unicard_qd_user_save_before_take ( ) ) {
        s_qd_take_refused = 1;
        return 0;
    };
    if ( s_qd_user.valid && !( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) ) s_qd_user.valid = 0;
    s_qd_user_took = 0;
    const int protect = unicard_qd_replay_protect ( );
    if ( !s_qd_user.valid ) {
        s_qd_user.type = (unsigned) g_qdisk.type;
        s_qd_user.connected = (unsigned) g_qdisk.connected;
        s_qd_user.valid = 1;
    };
    qdisk_activate_unicard_boot_loader ( );
    if ( protect ) qdisk_set_replay_protect ( 1 );
    snapshot_config_pin_ini_value ( "QDISK", "mz1f11_type", s_qd_user.type );
    snapshot_config_pin_ini_value ( "QDISK", "mz1f11_connected", s_qd_user.connected );
    return 1;
}


/**
 * @brief Uživatel po převzetí kartou zvolil Quick Disk sám? (zavaděč SROM, E24 F4)
 *
 * Karta Quick Disk převzala (unicard_qd_card_take()) a mechanika už není
 * typu UNICARD: zásah uživatele (menu Quick Disku, MCP), který platí do
 * příštího zapnutí nebo vypnutí karty (unicard_set_connected()). Když je
 * mechanika zase typu UNICARD (uživatel zvolil zavaděč, snapshot), patří
 * zase kartě.
 * @return 1 = mechanika patří uživateli a karta ji nevezme, 0 = ne.
 * @post Při 1 je volba uživatele z doby převzetí zapomenutá (mechanika už
 *       není kartě, unicard_qdisk_leave_boot_loader() ji nemá obnovovat).
 */
static int unicard_qd_user_took ( void ) {
    if ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) {
        s_qd_user_took = 0;
    } else if ( s_qd_user.valid ) {
        s_qd_user_took = 1;
        s_qd_user.valid = 0;
    };
    return s_qd_user_took;
}


/**
 * @brief Přepne Quick Disk ze zavaděče Unicard na MZ-1F11 s obrazem z nastavení.
 *
 * Bez Unicardu nemá zavaděč odkud být: mechanika připojená typu UNICARD
 * se přepne na MZ-1F11 (qdisk_deactivate_unicard_boot_loader()) a vloží
 * obraz z nastavení (`mz1f11_std_filepath` přes qdisk_open(); prázdná
 * cesta = prázdná mechanika), stejně jako start s MZ-1F11 bez Unicardu.
 * Jiná mechanika (MZ-1F11, virtuální, odpojená) se nemění. Mechanika,
 * kterou převzala karta, dostane zpět připojení a typ uživatele z doby
 * převzetí (E24 F6, unicard_qd_card_take()). Volá se při
 * odpojení Unicardu, ze startu, když Unicard připojený není, a při
 * připojení karty, která zavádí zavaděčem SROM (unicard_qd_loader_mode() 0).
 * Trvá-li ochrana po přehrání záznamu, dostane ji i vrácený obraz.
 */
static void unicard_qdisk_leave_boot_loader ( void ) {
    int qd_was_loader = QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD;
    qdisk_deactivate_unicard_boot_loader ( );
    /* Mechanika, kterou převzala karta, dostane zpět volbu uživatele (E24
     * F6): odpojená zůstane odpojená, virtuální virtuální. Typ UNICARD
     * uživatele (zavaděč zvolený v menu) bez karty nejde, mechanika je pak
     * MZ-1F11 a INI drží UNICARD. Když uživatel mechaniku mezitím přepnul
     * sám, platí jeho nová volba. */
    if ( qd_was_loader && s_qd_user.valid ) {
        if ( s_qd_user.type == QDISK_TYPE_VIRTUAL ) QDISK_SET_TYPE_VIRTUAL ( );
        if ( s_qd_user.connected != QDISK_CONNECTED ) {
            QDISK_SET_DISCONNECTED ( );
            qd_was_loader = 0;
        };
    };
    s_qd_user.valid = 0;
    if ( qd_was_loader ) {
        qdisk_open ( );
        if ( replay_media_protect_wanted ( ) ) qdisk_set_replay_protect ( 1 );
    };
}


void unicard_after_snapshot_load ( int prev_card_connected, unsigned qd_connected, unsigned qd_type ) {
    if ( !UNICARD_TEST_IS_CONNECTED ) return;
    if ( !( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) ) return;
    /* Převzetí se pozná podle mechaniky před načtením a po něm, ne podle
     * připojení karty (E26 N13): snapshot mechaniku převezme i kartě, která
     * připojená už byla, ale Quick Disk dosud nedržela. Mechaniku, kterou
     * karta držela už před načtením, nikdo nepřevzal: volba uživatele
     * z doby jejího převzetí platí dál. */
    if ( prev_card_connected && ( qd_connected == QDISK_CONNECTED ) && ( qd_type == QDISK_TYPE_UNICARD ) ) return;
    /* mechaniku převzala karta ze snapshotu: volba uživatele je stav
     * Quick Disku před načtením (mechanika tehdy kartě nepatřila) */
    s_qd_user.type = qd_type;
    s_qd_user.connected = qd_connected;
    s_qd_user.valid = 1;
    s_qd_user_took = 0;
    snapshot_config_pin_ini_value ( "QDISK", "mz1f11_type", s_qd_user.type );
    snapshot_config_pin_ini_value ( "QDISK", "mz1f11_connected", s_qd_user.connected );
}


/**
 * @brief Připojí nebo odpojí Unicard (menu, start podle INI).
 *
 * Připojení: při chybějícím SD rootu ho vytvoří, jinak (je-li zapnutá)
 * zkontroluje běhové soubory na SD a při nesouladu jen nastaví
 * g_unicard_runtime_mismatch_pending (dialog v UI) a nepřipojí; po
 * připojení přepne Quick Disk na zavaděč Unicard, pokud firmware nezavádí
 * zavaděčem SROM (card_boot_loader s volbou boot_srom, která se tu převezme
 * do boot_srom_active, unicard_qd_loader_mode(); jinak Quick Disk na
 * zavaděči vrátí na MZ-1F11; převzetí Quick Disku kartou si pamatuje
 * připojení a typ uživatele, E24 F6). Odpojení: zavře soubory
 * manažeru, vrátí uživateli mechaniky FDD, které karta drží (i když o nich
 * modul po snapshotu neví, E24 F2), a Quick Disk na zavaděči Unicard přepne
 * na volbu uživatele (MZ-1F11 s obrazem z nastavení `mz1f11_std_filepath`,
 * prázdná cesta = prázdná mechanika; odpojený nebo virtuální, když takový
 * byl před převzetím). Zapnutí i vypnutí karty ruší volbu Quick Disku,
 * kterou uživatel kartě vzal (E24 F4).
 *
 * Média se neuvolní bez uložení (rc-save2 F3): zapnutí, které převezme
 * Quick Disk, nejdřív uloží změny obrazu uživatele; vypnutí nejdřív uloží
 * změny obrazů karty v mechanikách FDD. Když uložení nejde (a zásah
 * nemá souhlas se zahozením, media_unsaved_discard_begin()), karta zůstane
 * ve stavu, v jakém byla, a unicard_take_refused_unsaved() vrátí 1.
 * Firmware se zavaděčem SROM převezme Quick Disk podle `qd.cfg` až během
 * zapnutí (unicard_host_qd_attach()); když obraz uživatele převzít nejde,
 * zapnutí platí, Quick Disk zůstane uživateli i se změnami (karta ho
 * převezme při dalším resetu MZ) a emulátor to ohlásí zprávou (revize R1).
 * Souhlas se zahozením platí jen pro médium, které se opravdu zavřelo
 * (media_unsaved_discard_keep_unreleased(), revize R3).
 *
 * @param conn Požadovaný stav; stejný jako dosavadní = nic.
 * @post Jednorázový obchvat kontroly běhových souborů je zrušený;
 *       unicard_take_refused_unsaved() hlásí jen toto volání.
 */
void unicard_set_connected ( en_UNICARD_CONNECTION conn ) {
    s_unicard_refused_unsaved = 0;
    unicard_set_connected_core ( conn );
    ( void ) media_unsaved_discard_keep_unreleased ( );
}


/**
 * @brief Připojení nebo odpojení bez úklidu souhlasu se zahozením (unicard_set_connected()).
 * @param conn Požadovaný stav.
 * @pre Emu vlákno; `s_unicard_refused_unsaved` vynulovaný volajícím.
 */
static void unicard_set_connected_core ( en_UNICARD_CONNECTION conn ) {

    if ( g_unicard.connected == conn ) return;

    if ( conn == UNICARD_CONNECTION_CONNECTED && !g_unicard.fw ) {
        /* stroj bez modulu firmwaru (build s vypnutým MZ_UNICARD_FW_*) */
        printf ( "WARNING: No Unicard firmware is available on this machine; the card stays disconnected\n" );
        s_unicard_bypass_runtime_check = 0;
        return;
    };

    if ( conn == UNICARD_CONNECTION_CONNECTED ) {
        char *path = unicard_get_sd_root_dirpath ( );
        /* Automatickou inicializaci SD (= vytvoření root dir + unicard/
         * subdir + runtime soubory mgr.mzf, mzfloader.mzq, mzfloader.cfg)
         * provedeme jen při prvotním setupu, kdy SD root neexistuje.
         * Pokud root existuje, předpokládáme že uživatel správu obsahu
         * řídí sám (= úmyslné smazání souboru se nesmí samočinně vrátit).
         * Pro manuální obnovu chybějících runtime souborů slouží akce
         * "Reinitialize Runtime" v topmenu (= unicard_reinit_sd_runtime). */
        if ( !g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
            if ( EXIT_SUCCESS != g_unicard.fw->runtime_install ( path ) ) {
                return;
            };
        } else if ( g_unicard.runtime_check_on_connect && !s_unicard_bypass_runtime_check ) {
            /* SD root existuje a check je zapnutý. Detekuj stav runtime
             * v {SD}/unicard/ a porovnej s aktuálním firmwarem. Pokud
             * stav není OK (= mismatch / nekonzistentní / chybějící
             * podadresář), nastav pending dialog flag a NEpřipojuj.
             * UI vrstva (menu_unicard.cpp) v dalším render frame otevře
             * modal s nabídkou {Reinit, Continue, Cancel}.
             *
             * Klasifikace stavů a chování:
             *   DETECTED + odpovídá fw          -> OK, pokračuj
             *   DETECTED + neodpovídá fw        -> dialog (mismatch verze)
             *   UNKNOWN                         -> dialog (nekompletní /
             *                                      nekonzistentní instalace
             *                                      - některý z MGR/mzq/cfg
             *                                      chybí nebo neladí)
             *   NO_DIR                          -> dialog ({SD}/unicard/
             *                                      podadresář neexistuje)
             *
             * UNKNOWN i NO_DIR triggerují dialog nově (dříve mlčeli) -
             * runtime checker má aktivně hlídat veškerý obsah runtime
             * adresáře, ne jen detekci verze. */
            const st_UNICARD_FW_DESC *detected = NULL;
            en_UNICARD_RUNTIME_CHECK rc = unicard_detect_runtime_fw ( &detected );
            int needs_dialog = 0;
            if ( rc == UNICARD_RUNTIME_CHECK_DETECTED && detected != g_unicard.fw ) {
                needs_dialog = 1;
            } else if ( rc == UNICARD_RUNTIME_CHECK_UNKNOWN ) {
                needs_dialog = 1;
            } else if ( rc == UNICARD_RUNTIME_CHECK_NO_DIR ) {
                needs_dialog = 1;
            }
            if ( needs_dialog ) {
                /* Stav kontroly zvlášť od příznaku dialogu: NO_DIR má hodnotu 0
                 * a dřív (i ve vydané 2.0.7) znamenal "žádný dialog", karta pak
                 * zůstala odpojená bez dotazu. */
                g_unicard_runtime_mismatch_state = (int) rc;
                g_unicard_runtime_mismatch_pending = 1;
                g_unicard_runtime_mismatch_detected = detected;
                return;
            }
        };
        /* Zapnutí, které převezme Quick Disk (zavádění přes Quick Disk, viz
         * unicard_qd_loader_mode() s nově platným boot_srom), nejdřív uloží
         * změny obrazu uživatele; když to nejde, karta zůstane vypnutá
         * a nic se nemění (rc-save2 F3). */
        if ( ( !g_unicard.fw->card_boot_loader || !g_unicard.boot_srom ) && !unicard_qd_user_save_before_take ( ) ) {
            s_unicard_refused_unsaved = 1;
            s_unicard_bypass_runtime_check = 0;
            return;
        };
        g_unicard.connected = UNICARD_CONNECTION_CONNECTED;
        /* zapnutí karty: volba zavaděče SROM a skrývání prázdné mechaniky A
         * platí do příštího resetu MZ */
        g_unicard.boot_srom_active = g_unicard.boot_srom;
        g_unicard.fdc_hide_empty_active = g_unicard.fdc_hide_empty;
        /* Zavádění přes Quick Disk: mechanika je typu UNICARD (zavaděč) už
         * před zapnutím firmwaru, aby obraz karty z `qd.cfg`, který firmware
         * při zapnutí vkládá (unicard_host_qd_attach()), dostal přednost
         * před zavaděčem a karta si ho zapamatovala (E18: uc3 0.37 bez
         * boot_srom; dřív se zavaděč vkládal až po zapnutí a obraz karty
         * otevřel až qdisk_open() bez vědomí firmwaru). */
        const int qd_loader = unicard_qd_loader_mode ( );
        /* Nové zapnutí: Quick Disk ještě karta nepřevzala. Volba uložená
         * při převzetí v dřívějším zapnutí tu zůstane, když kartu odpojil
         * snapshot (bez unicard_qdisk_leave_boot_loader()); platí ale stav
         * mechaniky teď (E24b). */
        s_qd_user.valid = 0;
        s_qd_user_took = 0;
        /* odmítnutí obrazu RAM disku platí jen pro toto zapnutí (E25c K2) */
        unicard_ramdisk_refused_set ( NULL );
        s_qd_take_refused = 0;
        if ( qd_loader ) ( void ) unicard_qd_card_take ( ); /* změny uložené výše */
        g_unicard.fw->connect ( );
        if ( s_qd_take_refused ) {
            /* Obraz `qd.cfg` (zavaděč SROM) nepřevzal Quick Disk uživatele se
             * změnami, které nejde uložit: zapnutí platí (karta je připojená,
             * zásah se neopakuje), Quick Disk zůstane uživateli a karta ho
             * převezme při dalším resetu MZ (revize R1). */
            fprintf ( stderr, "Unicard: the card is connected, but the Quick Disk stays with the user until its changes can be saved\n" );
            baseui_show_message_tr ( false, N_ ( "The Unicard card is connected, but it did not take over the Quick Disk: the disk in the drive has changes that cannot be saved. The disk stays in the drive. Make its file writable (or eject it without saving) and reset the MZ; the card then inserts its Quick Disk image." ) );
        };
        if ( !qd_loader ) {
            /* Firmware zavádí manažer sám (vlastní porty karty): Quick Disk
             * zůstává mechanikou podle nastavení (zavaděč z předchozího
             * firmwaru nebo z INI se vrátí na MZ-1F11), pokud do něj karta
             * při zapnutí nevložila vlastní obraz (unicard_host_qd_attach()). */
            if ( !unicard_card_qd_path ( ) ) unicard_qdisk_leave_boot_loader ( );
            printf ( "INFO: The Unicard device is connected. Press RESET (F12) for boot into Unicard Manager\n" );
        } else {
            printf ( "INFO: The Unicard device is connected. Press RESET (F12) + Q for boot into Unicard Manager\n" );
        };
    } else {
        /* Vypnutí vrátí mechaniky FDD uživateli a obrazy karty v nich zavře:
         * nejdřív uložit jejich změny (režim cached podle nastavení
         * mechaniky); když to nejde, karta zůstane zapnutá a nic se nemění
         * (rc-save2 F3; dřív se obrazy zavřely bez kontroly). */
        if ( !unicard_card_fdc_save_all ( ) ) {
            s_unicard_refused_unsaved = 1;
            s_unicard_bypass_runtime_check = 0;
            return;
        };
        if ( g_unicard.fw ) g_unicard.fw->disconnect ( ); // pozavirat otevrene deskriptory
        /* mechaniky, které karta drží, i ty, o kterých modul po snapshotu
         * neví (E24 F2) */
        unicard_host_fdc_release_all ( );
        unicard_ramdisk_refused_set ( NULL );
        g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
        s_qd_user_took = 0;
        unicard_card_qd_path_set ( NULL );
        /* druhá mechanika Quick Disk patří kartě: bez karty prázdná (porty volné) */
        qdisk_aux_close ( );
        unicard_qdisk_leave_boot_loader ( );
        printf ( "INFO: The Unicard device is disconnected\n" );
    };
    /* Bypass flag je one-shot - po jakémkoli set_connected resetujeme. */
    s_unicard_bypass_runtime_check = 0;
}


/**
 * @brief Inicializace Unicardu při startu: nastavení z INI, připojení.
 *
 * Zaregistruje sekci `[UNICARD]`, načte ji a připojí Unicard podle INI
 * (unicard_set_connected()). Když Unicard připojený není, Quick Disk na
 * zavaděči Unicard přepne na MZ-1F11 s obrazem z nastavení
 * (unicard_qdisk_leave_boot_loader()).
 *
 * @pre g_cfgmain existuje; Quick Disk je inicializovaný (qdisk_init()).
 */
void unicard_init ( void ) {

    g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
    g_unicard.readonly = 0;
    g_unicard.fw = unicard_fw_default_for ( g_mzarch_platform_numeric );
    g_unicard.runtime_check_on_connect = 1;
    g_unicard.qd_auto_change = 1;
    g_unicard.boot_srom = 0;
    g_unicard.boot_srom_active = 0;
    g_unicard.fdc_hide_empty = 0;
    g_unicard.fdc_hide_empty_active = 0;
    g_unicard.net_cable = 1;
    g_unicard.net_allow_loopback = 0;
    g_unicard.sd_min_free_mb = UNICARD_SD_MIN_FREE_MB_DEFAULT;
    g_unicard.work_dir = (char*) baseui_tools_mem_alloc0 ( 2 );
    g_unicard.work_dir[0] = '/';

    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, "UNICARD" );

    /* Default Unicard CONNECTED na všech platformách. Po implementaci
     * dual-FW (uc1 jen MZ-800, uc3 pro všechny) + SC3SROM mzfloader
     * + V2.11b managery per-mzarch je Unicard funkční na MZ-800, MZ-700
     * i MZ-1500 hned po fresh installu - není důvod ho defaultně vypínat.
     * Existující uživatelé s ini souborem si zachovají vlastní stav. */
    int default_conn = UNICARD_CONNECTION_CONNECTED;
    g_elm_connected = cfgmodule_register_new_element ( cmod, "connected", CFGENTYPE_BOOL, default_conn );
    cfgelement_set_handlers ( g_elm_connected, (void*) NULL, (void*) &g_unicard.connected );
    g_elm_sd_root = cfgmodule_register_new_element ( cmod, "sd_root", CFGENTYPE_TEXT, UNICARD_DEFAULT_SD_ROOT );

    /* Default R/W (0) - existující uživatelé bez záznamu si nepoznají
     * žádnou změnu chování. Bind oba směry pro persistenci přes
     * shutdown -> restart (propagate handler načte uloženou hodnotu
     * z INI do g_unicard.readonly při cfgmodule_propagate). */
    g_elm_readonly = cfgmodule_register_new_element ( cmod, "readonly", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( g_elm_readonly, (void*) &g_unicard.readonly, (void*) &g_unicard.readonly );

    /* Automatická výměna obrazu Quick Disku karty (E9d): výchozí zapnuto =
     * chování karty; bind oba směry jako readonly. */
    g_elm_qd_auto_change = cfgmodule_register_new_element ( cmod, "qd_auto_change", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( g_elm_qd_auto_change, (void*) &g_unicard.qd_auto_change, (void*) &g_unicard.qd_auto_change );

    /* Zavádění manažeru zavaděčem karty SROM (E18): výchozí vypnuto -
     * záměrná odchylka od skutečné karty (karta v emulátoru nepřebírá
     * zavádění); bind oba směry jako readonly. Od plánu R1 hodnotu určuje
     * ROM Disk ve stavu Unicard (háček s_boot_srom_ini_hook níže), klíč se
     * ukládá dál kvůli starším verzím emulátoru. */
    g_elm_boot_srom = cfgmodule_register_new_element ( cmod, "boot_srom", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( g_elm_boot_srom, (void*) &g_unicard.boot_srom, (void*) &g_unicard.boot_srom );

    /* Skrývání prázdné mechaniky A před IPL (firmware 0.37): výchozí vypnuto
     * - řadič FDC je zařízení emulátoru (rozhodnutí Michala 2026-12-06);
     * bind oba směry. Starší INI s boot_srom = 1 ho zapne (háček ROM disku). */
    g_elm_fdc_hide_empty = cfgmodule_register_new_element ( cmod, "fdc_hide_empty", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( g_elm_fdc_hide_empty, (void*) &g_unicard.fdc_hide_empty, (void*) &g_unicard.fdc_hide_empty );

    /* Síť karty (E7b): kabel výchozí zapojený (rozhodnutí O1), loopback
     * výchozí zakázaný; bind oba směry jako readonly. Virtuální server DHCP
     * jako text adres IPv4 (ověří se po načtení INI). */
    g_elm_net_cable = cfgmodule_register_new_element ( cmod, "net_cable", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( g_elm_net_cable, (void*) &g_unicard.net_cable, (void*) &g_unicard.net_cable );
    g_elm_net_allow_loopback = cfgmodule_register_new_element ( cmod, "net_allow_loopback", CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( g_elm_net_allow_loopback, (void*) &g_unicard.net_allow_loopback, (void*) &g_unicard.net_allow_loopback );
    for ( int i = 0; i < UNICARD_DHCP_KEYS; i++ ) {
        s_dhcp_keys[i].elm = cfgmodule_register_new_element ( cmod, (char*) s_dhcp_keys[i].name, CFGENTYPE_TEXT, s_dhcp_keys[i].def );
    };
    /* Pravidla sítě (E17): profil a vlastní pravidla jako text, ověří se
     * po načtení INI (unicard_net_rules_load()). */
    g_elm_net_profile = cfgmodule_register_new_element ( cmod, "net_profile", CFGENTYPE_TEXT,
                                                         unicard_net_profile_name ( UNICARD_NET_PROFILE_DEFAULT ) );
    g_elm_net_allow = cfgmodule_register_new_element ( cmod, "net_allow", CFGENTYPE_TEXT, "" );
    g_elm_net_deny = cfgmodule_register_new_element ( cmod, "net_deny", CFGENTYPE_TEXT, "" );

    /* Rezerva volného místa na disku SD (E17, E16 varianta A): UNSIGNED
     * s mezemi, bind oba směry. */
    g_elm_sd_min_free_mb = cfgmodule_register_new_element ( cmod, "sd_min_free_mb", CFGENTYPE_UNSIGNED,
                                                            UNICARD_SD_MIN_FREE_MB_DEFAULT, 0, UNICARD_SD_MIN_FREE_MB_MAX );
    cfgelement_set_handlers ( g_elm_sd_min_free_mb, (void*) &g_unicard.sd_min_free_mb, (void*) &g_unicard.sd_min_free_mb );

    /* Volba simulované verze firmwaru: INI klíč fw_version nese starý kód
     * popisovače (st_UNICARD_FW_DESC.legacy_code; BOOL 0 = uc1, 1 = uc3).
     *
     * Výchozí hodnota je kód výchozího firmwaru stroje (první záznam registru
     * dostupný na stroji, unicard_fw_default_for()): na MZ-800 uc1 (rev.60),
     * který je v registru první (výchozí zůstal jako před rozdělením na
     * moduly); na ostatních strojích uc3 0.26 (uc1 existuje jen pro MZ-800).
     * Na MZ-800 znamená kód 1 firmware 0.37 (první uc3 v registru).
     *
     * Bind oba směry: propagate handler -> hodnota z INI se po cfgmodule_propagate
     * zapíše do s_fw_ini_code (převod na popisovač níže); save handler -> při
     * shutdown se z téhož pointeru čte aktuální hodnota a uloží do INI. */
    s_fw_ini_code = ( g_unicard.fw && g_unicard.fw->legacy_code >= 0 ) ? g_unicard.fw->legacy_code : 0;
    g_elm_fw_version = cfgmodule_register_new_element ( cmod, "fw_version", CFGENTYPE_BOOL, s_fw_ini_code );
    cfgelement_set_handlers ( g_elm_fw_version, (void*) &s_fw_ini_code, (void*) &s_fw_ini_code );

    /* Firmware identifikátorem z registru (unicard_fw.h); má přednost před
     * fw_version, který zůstává kvůli starším INI a starším verzím emulátoru.
     * Výchozí "" = klíč v INI není (rozhodne fw_version). Po startu se
     * nastaví na zvolený firmware a uloží se s INI. */
    g_elm_firmware = cfgmodule_register_new_element ( cmod, "firmware", CFGENTYPE_TEXT, "" );

    /* Default 1 = při Connect ověřit, zda SD runtime odpovídá nastavené
     * verzi firmware. Mismatch triggeruje dialog s nabídkou reinit. */
    g_elm_runtime_check_on_connect = cfgmodule_register_new_element ( cmod, "runtime_check_on_connect", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( g_elm_runtime_check_on_connect, (void*) &g_unicard.runtime_check_on_connect, (void*) &g_unicard.runtime_check_on_connect );

    /* Který FDC řadič Unicard API spravuje (0=none, 1=FDC0, 2=FDC1).
     * Default FDC0 = zpětně kompatibilní (Unicard dosud spravoval primární
     * FDC). Pole je int, UNSIGNED handler zapisuje 4 B (hodnoty 0..2).
     * UNSIGNED chce za výchozí hodnotou i meze (min, max): bez nich knihovna
     * četla nepředané argumenty, meze vyšly nesmyslné (0xffffffff až 0)
     * a hodnota ze souboru se nikdy nepoužila. */
    g_elm_managed_fdc = cfgmodule_register_new_element ( cmod, "managed_fdc", CFGENTYPE_UNSIGNED, UNICARD_MANAGED_FDC_FDC0,
                                                         UNICARD_MANAGED_FDC_NONE, UNICARD_MANAGED_FDC_FDC1 );
    cfgelement_set_handlers ( g_elm_managed_fdc, (void*) &g_unicard.managed_fdc, (void*) &g_unicard.managed_fdc );

    cfgmodule_parse ( cmod );
    /* Propaguj hodnoty z INI do target proměnných (g_unicard.*).
     * Existující connected/readonly to obchází manuálně (viz níže),
     * pro nové fw_version/runtime_check_on_connect to děláme cestou
     * standardní cfgmodule_propagate (= projde všechny elementy s
     * propagate_value_handler). */
    cfgmodule_propagate ( cmod );
    /* ROM Disk rozhodne o volbě zavaděče SROM ze staršího INI (plán R1);
     * prvek INI pak nese výslednou hodnotu */
    if ( s_boot_srom_ini_hook ) {
        g_unicard.boot_srom = s_boot_srom_ini_hook ( g_unicard.boot_srom ) ? 1 : 0;
        cfgelement_set_bool_value ( g_elm_boot_srom, g_unicard.boot_srom );
    };
    /* Kořen SD vůči cfg_dir; prázdný sd_root z INI nahradí výchozím. */
    unicard_sd_root_update ( );

    if ( g_unicard.sd_min_free_mb > UNICARD_SD_MIN_FREE_MB_MAX ) g_unicard.sd_min_free_mb = UNICARD_SD_MIN_FREE_MB_MAX;

    /* Síť karty: vrstva hostitele (režim offline z prostředí), kabel
     * a pravidla z INI; neplatné adresy DHCP nahradit výchozími. */
    unicard_net_host_init ( );
    g_unicard.net_cable = g_unicard.net_cable ? 1 : 0;
    unicard_net_host_set_cable ( g_unicard.net_cable );
    unicard_net_rules_load ( );
    for ( int i = 0; i < UNICARD_DHCP_KEYS; i++ ) {
        if ( !unicard_net_host_parse_ipv4 ( cfgelement_get_text_value ( s_dhcp_keys[i].elm ), NULL ) ) {
            g_warning ( "Unicard: invalid [UNICARD] %s '%s', using %s", s_dhcp_keys[i].name,
                        cfgelement_get_text_value ( s_dhcp_keys[i].elm ), s_dhcp_keys[i].def );
            cfgelement_set_text_value ( s_dhcp_keys[i].elm, (char*) s_dhcp_keys[i].def );
        };
    };

    /* INI -> popisovač. Firmware, který na stroji neexistuje (např.
     * uc1 z INI jiného stroje), nahradí výchozí firmware stroje. */
    g_unicard.fw = unicard_fw_from_ini ( cfgelement_get_text_value ( g_elm_firmware ), s_fw_ini_code );
    en_UNICARD_CONNECTION conn = cfgelement_get_bool_value ( g_elm_connected );
    if ( !g_unicard.fw ) {
        /* Stroj bez modulu firmwaru (build s vypnutým MZ_UNICARD_FW_*): karta
         * je nedostupná (menu, MCP, snapshot), INI drží volbu uživatele beze
         * změny (connected, firmware i fw_version se uloží, jak byly). */
        printf ( "WARNING: No Unicard firmware module is built for MZ-%d; the Unicard is not available\n",
                 g_mzarch_platform_numeric );
        cfgelement_pin_save_value ( g_elm_connected, conn );
        unicard_qdisk_leave_boot_loader ( );
        return;
    };
    cfgelement_set_text_value ( g_elm_firmware, (char*) g_unicard.fw->id );
    if ( g_unicard.fw->legacy_code >= 0 ) {
        s_fw_ini_code = g_unicard.fw->legacy_code;
        cfgelement_set_bool_value ( g_elm_fw_version, s_fw_ini_code );
    };

    unicard_set_connected ( conn );

    if ( !UNICARD_TEST_IS_CONNECTED ) unicard_qdisk_leave_boot_loader ( );
}


void unicard_exit ( void ) {
    /* Zařízení emulátoru už skončila (fdc_exit, qdisk_exit, ramdisc_exit): modul
     * je při odpojení nevrací do nastavení uživatele, INI ho drží beze změny. */
    s_unicard_exiting = 1;
    if ( g_unicard.fw ) g_unicard.fw->disconnect ( );
    unicard_card_qd_path_set ( NULL );
    unicard_net_host_exit ( );
    baseui_tools_mem_free ( g_unicard.work_dir );
    g_free ( s_sd_root_resolved );
    s_sd_root_resolved = NULL;
    unicard_ramdisk_refused_set ( NULL );
}


/**
 * @brief Je cesta obrazem zavaděče karty `.../unicard/mzfloader.mzq` (lomítko i zpětné lomítko)?
 * @param path Cesta (UTF-8).
 * @return 1 ano, 0 ne.
 */
static int unicard_is_loader_path ( const char *path ) {
    static const char tail[] = UNICARD_UNIMGR_DIR "/" UNICARD_UNIMGR_MZFLOADER_MZQ;
    size_t pl = strlen ( path ), tl = strlen ( tail );
    if ( pl < tl + 1 ) return 0;
    const char *t = path + pl - tl;
    if ( ( t[-1] != '/' ) && ( t[-1] != 0x5C ) ) return 0;     /* 5Ch = zpětné lomítko */
    for ( size_t i = 0; i < tl; i++ ) {
        char c = ( t[i] == 0x5C ) ? '/' : t[i];
        if ( c != tail[i] ) return 0;
    }
    return 1;
}


void unicard_reset ( void ) {
    if ( !UNICARD_TEST_IS_CONNECTED ) return;
    /* Volba zavaděče SROM (E18) se uplatní resetem MZ: modul podle
     * boot_srom_active zavaděč podává nebo ne, Quick Disk se při změně
     * přepne na zavaděč karty nebo zpět na MZ-1F11 (obraz karty z qd.cfg
     * zůstává, vloží ho modul v reset). */
    int srom_was = g_unicard.boot_srom_active;
    g_unicard.boot_srom_active = g_unicard.boot_srom;
    g_unicard.fdc_hide_empty_active = g_unicard.fdc_hide_empty;
    g_unicard.fw->reset ( );
    if ( g_unicard.fw->card_boot_loader && ( srom_was != g_unicard.boot_srom_active ) && !unicard_card_qd_path ( ) ) {
        if ( unicard_qd_loader_mode ( ) ) {
            /* obraz uživatele se změnami, které nejde uložit, zůstane
             * uživateli (zpráva na stderr, rc-save2 F3) */
            ( void ) unicard_qd_card_take ( );
        } else {
            unicard_qdisk_leave_boot_loader ( );
        };
    };

    /* QD bootstrap remount na machine reset:
     * Pokud je QD nakonfigurován jako Unicard bootstrap (type=UNICARD),
     * znovu otevře QD image. Důvod: typický scénář je, že emu při startu
     * nenašel {SD}/unicard/mzfloader.mzq a namountoval SDERR fallback;
     * uživatel mezitím soubor do SD doplnil a očekává, že po stisknutí
     * Reset se začne bootovat z reálného mzfloader.mzq, ne stále z SDERR.
     * qdisk_close + qdisk_open re-evaluuje existenci souboru a vybere
     * příslušný mount (file nebo fallback). */
    if ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD && unicard_qd_loader_available ( ) && !unicard_card_qd_path ( ) ) {
        /* Obraz Quick Disku karty (unicard_card_qd_path()) vložil modul v reset
         * (unicard_host_qd_attach()), zavaděč se pak znovu nevkládá.
         * Přehrání záznamu vstupů: cesta zavaděče je v otisku stavu (`qdisk`,
         * pole `filename`) a ve startovním snapshotu je cesta z místa záznamu.
         * Zavaděč se znovu vloží z kořene SD přehrávání, ale jméno zůstane
         * to ze záznamu, aby otisk nezávisel na poloze kořene SD na hostiteli
         * (jinak přehrání s jiným kořenem SD rozjelo na prvním resetu). */
        char *old = ( g_replay_mode == REPLAY_MODE_PLAYING ) ? g_strdup ( g_qdisk.filename ) : NULL;
        qdisk_reopen ( );
        if ( old && unicard_is_loader_path ( old ) && unicard_is_loader_path ( g_qdisk.filename ) ) {
            g_strlcpy ( g_qdisk.filename, old, sizeof ( g_qdisk.filename ) );
        };
        g_free ( old );
    };
}


int unicard_port_is_mapped ( uint8_t port_lsb ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return 0;
    if ( port_lsb == 0x50 || port_lsb == 0x51 ) return 1;
    if ( port_lsb == 0x52 || port_lsb == 0x53 ) return g_unicard.fw->mirror_ports ? 1 : 0;
    return 0;
}


en_UNICARD_FW_PORT unicard_port_read_ex ( uint16_t addr, uint8_t *data ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->port_read ) return UNICARD_FW_PORT_NOT_MINE;
    return g_unicard.fw->port_read ( addr, data );
}


en_UNICARD_FW_PORT unicard_port_write_ex ( uint16_t addr, uint8_t data ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->port_write ) return UNICARD_FW_PORT_NOT_MINE;
    return g_unicard.fw->port_write ( addr, data );
}


/**
 * @brief Přidá čekací takty karty do právě běžícího cyklu procesoru.
 *
 * Stejně jako čekací takt monitorové ROM (mz700_memory.c, mz1500_memory.c):
 * z80_add_wait_states() a saturovaný součet v
 * g_mzarch_main.instruction_wait_tstates (trace-suite). Čas GDG se tu
 * nedorovnává; dorovná ho nejbližší synchronizace uvnitř instrukce nebo konec
 * instrukce.
 * @param tstates Počet taktů T (0 = nic).
 * @pre Emu vlákno, uvnitř cyklu procesoru (ne přístup debuggeru).
 */
static void unicard_cpu_wait ( unsigned tstates ) {
    if ( !tstates || !g_mzarch_main.cpu ) return;
    z80_add_wait_states ( g_mzarch_main.cpu, (int) tstates );
    uint64_t sum = (uint64_t) g_mzarch_main.instruction_wait_tstates + tstates;
    g_mzarch_main.instruction_wait_tstates = ( sum > 0xFFFFFFFFu ) ? 0xFFFFFFFFu : (uint32_t) sum;
}


/**
 * @brief Čekací takty přístupu na port karty podle modulu firmwaru (port_wait).
 *
 * Přístup debuggeru (devbus_access_is_debugger()) se neprodlužuje a stav
 * akumulátoru modulu nemění.
 * @param addr Port karty.
 * @param is_write 1 = zápis, 0 = čtení.
 */
static void unicard_port_wait ( en_UNICARD_FW_ADDR addr, int is_write ) {
    if ( !g_unicard.fw->port_wait || devbus_access_is_debugger ( ) ) return;
    unicard_cpu_wait ( g_unicard.fw->port_wait ( addr, is_write ) );
}


void unicard_snoop_write_wait ( uint16_t addr ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->snoop_wait ) return;
    if ( devbus_access_is_debugger ( ) ) return;
    unicard_cpu_wait ( g_unicard.fw->snoop_wait ( addr ) );
}


GByteArray* unicard_state_blob ( void ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->state_save ) return NULL;
    GByteArray *out = g_byte_array_new ( );
    g_unicard.fw->state_save ( out );
    return out;
}


/**
 * @brief Načtený stav zapíná kartu: prázdný Quick Disk karty dostane obraz ze stavu.
 *
 * Platí jen po dobu state_load v unicard_state_apply_ex() (emu vlákno,
 * emulace v pauze), čte ho unicard_host_qd_state_sync(). Mimo něj 0.
 */
static int s_qd_sync_fill_empty = 0;


int unicard_state_apply ( const st_UNICARD_FW_DESC *fw, en_UNICARD_CONNECTION connected, const uint8_t *blob, size_t len ) {
    return unicard_state_apply_ex ( fw, g_unicard.connected, connected, blob, len );
}


int unicard_state_apply_ex ( const st_UNICARD_FW_DESC *fw, en_UNICARD_CONNECTION prev_connected,
                             en_UNICARD_CONNECTION connected, const uint8_t *blob, size_t len ) {
    const st_UNICARD_FW_DESC *old = g_unicard.fw;
    /* Dosavadní firmware: zavřít, co má otevřené, bez zápisu na SD. */
    if ( old && old != fw && old->state_load ) old->state_load ( NULL, 0 );
    g_unicard.fw = fw;
    /* bez firmwaru (stroj bez modulu) karta připojená být nemůže */
    g_unicard.connected = fw ? connected : UNICARD_CONNECTION_DISCONNECTED;
    if ( !fw || !fw->state_load ) return 0;
    /* Snapshot Quick Disku se načítá dřív: zapíná-li stav kartu, otevřel
     * mechaniku typu UNICARD bez karty a nechal ji prázdnou (E24c C). Při
     * přehrávání záznamu ne: prázdnou mechaniku tam nechalo přehrání. */
    s_qd_sync_fill_empty = ( prev_connected != UNICARD_CONNECTION_CONNECTED && g_unicard.connected == UNICARD_CONNECTION_CONNECTED
                             && g_replay_mode != REPLAY_MODE_PLAYING ) ? 1 : 0;
    int res = fw->state_load ( ( connected == UNICARD_CONNECTION_CONNECTED ) ? blob : NULL, len );
    s_qd_sync_fill_empty = 0;
    return ( connected == UNICARD_CONNECTION_CONNECTED ) ? res : 0;
}


void unicard_state_hash ( GChecksum *cs ) {
    uint32_t v = (uint32_t) g_unicard.connected;
    g_checksum_update ( cs, (const guchar*) &v, sizeof ( v ) );
    const char *id = g_unicard.fw ? g_unicard.fw->id : "";
    g_checksum_update ( cs, (const guchar*) id, (gssize) strlen ( id ) + 1 );
    GByteArray *blob = unicard_state_blob ( );
    /* Vypnutá výměna obrazu QD karty mění chování stroje; zapnutá (výchozí)
     * otisk nemění, aby otisky dřívějších záznamů zůstaly stejné. */
    if ( blob && !g_unicard.qd_auto_change ) g_checksum_update ( cs, (const guchar*) "qd_auto_change=0", 16 );
    /* Zavaděč SROM (E18): dřívější záznamy běžely se zapnutým (1, 1) a otisk
     * pro ně zůstává stejný; jiná hodnota volby nebo platné hodnoty ano. */
    if ( blob && g_unicard.fw && g_unicard.fw->card_boot_loader && !( g_unicard.boot_srom && g_unicard.boot_srom_active ) ) {
        char m[24];
        int n = snprintf ( m, sizeof ( m ), "boot_srom=%d/%d", g_unicard.boot_srom ? 1 : 0, g_unicard.boot_srom_active ? 1 : 0 );
        g_checksum_update ( cs, (const guchar*) m, n );
    };
    /* Skrývání prázdné mechaniky A (2026-12-06): dřívější verze (mz800new do
     * 4604bd8c6) skrývaly vždy (1, 1) a převod starého snapshotu dá totéž,
     * otisk dřívějších záznamů zůstává stejný; jiná hodnota volby nebo
     * platné hodnoty značku přidá. */
    if ( blob && g_unicard.fw && g_unicard.fw->fdc_hide_empty
         && !( g_unicard.fdc_hide_empty && g_unicard.fdc_hide_empty_active ) ) {
        char m[24];
        int n = snprintf ( m, sizeof ( m ), "fdc_hide=%d/%d", g_unicard.fdc_hide_empty ? 1 : 0, g_unicard.fdc_hide_empty_active ? 1 : 0 );
        g_checksum_update ( cs, (const guchar*) m, n );
    };
    if ( blob ) {
        v = blob->len;
        g_checksum_update ( cs, (const guchar*) &v, sizeof ( v ) );
        g_checksum_update ( cs, blob->data, blob->len );
        g_byte_array_unref ( blob );
    }
}


int unicard_has_extra_ports ( void ) {
    return ( UNICARD_TEST_IS_CONNECTED && g_unicard.fw && g_unicard.fw->port_read ) ? 1 : 0;
}


int unicard_has_port_write ( void ) {
    return ( UNICARD_TEST_IS_CONNECTED && g_unicard.fw && g_unicard.fw->port_write ) ? 1 : 0;
}


int unicard_qd_loader_available ( void ) {
    /* Zavaděč `mzfloader.mzq` mají všechny firmwary (u 0.37 vedle zavaděče
     * SROM, E18): nabízí se bez ohledu na boot_srom. */
    return ( UNICARD_TEST_IS_CONNECTED && g_unicard.fw ) ? 1 : 0;
}


int unicard_host_ramdisk_peek ( uint8_t *buf, unsigned len ) {
#if CFG_HWEXT_HAVE_RAMDISK
    const st_RAMDISKMEDIUM *m = ramdisk_std_active ( );   /* overlay karty, jinak uživatelské médium */
    if ( !m->connected || !m->memory ) return 0;
    if ( buf && len ) memcpy ( buf, m->memory, ( len > 0x10000u ) ? 0x10000u : len ); /* banka 0, banka má 64 KB (ramdisk.c DEF_BANK_SIZE) */
    return 1;
#else
    (void) buf;
    (void) len;
    return 0;
#endif
}


uint8_t unicard_host_fdc_track ( uint8_t *track, int *drive0_mounted ) {
    st_FDC *fdc = unicard_managed_fdc_instance ( );
    if ( !fdc || !fdc->connected ) return 0;
    if ( track ) {
        uint8_t v = fdc->wd279x.regTRACK;
        *track = ( fdc->bus_xlate == FDC_BUS_XLATE_INVERT ) ? (uint8_t) ~v : v;
    }
    if ( drive0_mounted ) *drive0_mounted = fdc_test_drive_id_mounted ( fdc, 0 ) ? 1 : 0;
    return ( fdc == &g_fdc[FDC0] ) ? 0xD9 : 0x59;
}


void unicard_write_byte ( uint16_t port, uint8_t data ) {
    switch ( port & 0xff ) {
        case 0x50:
        case 0x51:
        case 0x52:
        case 0x53:
            if ( ( ( port & 0xff ) >= 0x52 ) && !g_unicard.fw->mirror_ports ) break;
            if ( g_unicard.fw->write_ex ) {
                g_unicard.fw->write_ex ( (en_UNICARD_FW_ADDR) ( ( port & 0xff ) - 0x50 ), data, (uint8_t) ( port >> 8 ) );
            } else {
                g_unicard.fw->write ( (en_UNICARD_FW_ADDR) ( ( port & 0xff ) - 0x50 ), data );
            };
            unicard_port_wait ( (en_UNICARD_FW_ADDR) ( ( port & 0xff ) - 0x50 ), 1 );
            break;
        default:
            fprintf ( stderr, "%s():%d - Unsupported Unicard port 0x%02x\n", __func__, __LINE__, port );
    };
}


uint8_t unicard_read_byte ( uint16_t port ) {
    uint8_t ret = 0x00;

    switch ( port & 0xff ) {
        case 0x50:
        case 0x51:
            ret = g_unicard.fw->read ( ( port & 0x01 ) ? UNICARD_FW_ADDR_DATA : UNICARD_FW_ADDR_CMD );
            unicard_port_wait ( ( port & 0x01 ) ? UNICARD_FW_ADDR_DATA : UNICARD_FW_ADDR_CMD, 0 );
            break;
        case 0x52:
        case 0x53:
            if ( g_unicard.fw->mirror_ports ) {
                ret = g_unicard.fw->read ( (en_UNICARD_FW_ADDR) ( ( port & 0xff ) - 0x50 ) );
                unicard_port_wait ( (en_UNICARD_FW_ADDR) ( ( port & 0xff ) - 0x50 ), 0 );
            };
            break;
        default:
            fprintf ( stderr, "%s():%d - Unsupported Unicard port 0x%02x\n", __func__, __LINE__, port );
    };
    return ret;
}


void unicard_read_rtc ( st_UNICARD_RTC *rtc ) {
    /* Záznam a přehrání vstupů: hodiny z emulovaného času (stejné při
     * přehrání), jinak hostitelský místní čas. */
    int y, mo, d, h, mi, s;
    if ( replay_rtc_now ( &y, &mo, &d, &h, &mi, &s ) ) {
        rtc->year = (uint16_t) y;
        rtc->month = (uint8_t) mo;
        rtc->day = (uint8_t) d;
        rtc->hour = (uint8_t) h;
        rtc->min = (uint8_t) mi;
        rtc->sec = (uint8_t) s;
        return;
    };
    GTimeZone *tz = g_time_zone_new_local ( );
    GDateTime *datetime = g_date_time_new_now ( tz );
    rtc->year = g_date_time_get_year ( datetime );
    rtc->month = g_date_time_get_month ( datetime );
    rtc->day = g_date_time_get_day_of_month ( datetime );
    rtc->hour = g_date_time_get_hour ( datetime );
    rtc->min = g_date_time_get_minute ( datetime );
    rtc->sec = g_date_time_get_second ( datetime );
    g_time_zone_unref ( tz );
    g_date_time_unref ( datetime );
}


int64_t unicard_read_rtc_utc ( void ) {
    int64_t t;
    if ( replay_rtc_utc_now ( &t ) ) return t;
    return (int64_t) ( g_get_real_time ( ) / G_USEC_PER_SEC );
}




void unicard_set_readonly ( int readonly ) {
    int prev = g_unicard.readonly;
    g_unicard.readonly = readonly ? 1 : 0;
    /* Read-only SD chrání soubory na SD hned: média, která karta vložila
     * do zařízení emulátoru dřív, se přestanou zapisovat zpět. */
    if ( !prev && g_unicard.readonly ) unicard_host_media_discard ( );
    /* Reset per-session warning counteru při změně stavu, aby uživatel
     * dostal info po opakovaném zapnutí. */
    g_unicard_ro_warned = 0;
    if ( !prev && g_unicard.readonly ) {
        g_message ( "Unicard: SD card switched to read-only mode (write attempts will be blocked)" );
    } else if ( prev && !g_unicard.readonly ) {
        g_message ( "Unicard: SD card switched to read-write mode" );
    }
}

en_UNICARD_MANAGED_FDC unicard_get_managed_fdc ( void ) {
    return ( en_UNICARD_MANAGED_FDC ) g_unicard.managed_fdc;
}

void unicard_set_managed_fdc ( en_UNICARD_MANAGED_FDC managed_fdc ) {
    /* Nastav pole; persistence do INI proběhne přes SAVE handler cfg
     * elementu (čte g_unicard.managed_fdc při shutdown). Ovlivní jen
     * budoucí FDD operace - aktuální mounty zůstávají. */
    g_unicard.managed_fdc = ( int ) managed_fdc;
}


void unicard_set_qd_auto_change ( int enabled ) {
    g_unicard.qd_auto_change = enabled ? 1 : 0;
}


int unicard_get_qd_auto_change ( void ) {
    return g_unicard.qd_auto_change ? 1 : 0;
}


void unicard_set_boot_srom ( int enabled ) {
    /* Menu karty čte volbu při vykreslení pod zámkem stavu zařízení: změna
     * jen pod ním (zásah z menu ho drží, cesta MCP ho tu vezme; N02). */
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    g_unicard.boot_srom = enabled ? 1 : 0;
    if ( g_elm_boot_srom ) cfgelement_set_bool_value ( g_elm_boot_srom, g_unicard.boot_srom );
    if ( took_lock ) device_state_unlock ( );
}


void unicard_set_fdc_hide_empty ( int enabled ) {
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    g_unicard.fdc_hide_empty = enabled ? 1 : 0;
    if ( g_elm_fdc_hide_empty ) cfgelement_set_bool_value ( g_elm_fdc_hide_empty, g_unicard.fdc_hide_empty );
    if ( took_lock ) device_state_unlock ( );
}


int unicard_get_fdc_hide_empty ( void ) {
    return g_unicard.fdc_hide_empty ? 1 : 0;
}


int unicard_get_fdc_hide_empty_active ( void ) {
    return g_unicard.fdc_hide_empty_active ? 1 : 0;
}


int unicard_fdc_hide_empty_available ( void ) {
    return ( UNICARD_TEST_IS_CONNECTED && g_unicard.fw && g_unicard.fw->fdc_hide_empty ) ? 1 : 0;
}


int unicard_fdc_ipl_hide_predict ( void ) {
    if ( !unicard_fdc_hide_empty_available ( ) || !g_unicard.fdc_hide_empty ) return 0;
    /* modul skrývá jen spravovaný řadič a IPL čte registr stopy jen na 0D9h: před IPL jde skrýt jen FDC0 */
    if ( g_unicard.managed_fdc != UNICARD_MANAGED_FDC_FDC0 ) return 0;
    st_FDC *fdc = &g_fdc[FDC0];
    if ( !fdc->connected ) return 0;
    if ( !fdc_test_drive_id_mounted ( fdc, 0 ) ) return 1;
    return g_unicard.fw->fdc_hide_drive_a ? g_unicard.fw->fdc_hide_drive_a ( ) : 0;
}


void unicard_set_boot_srom_ini_hook ( unicard_boot_srom_ini_hook_t hook ) {
    s_boot_srom_ini_hook = hook;
}


int unicard_get_boot_srom ( void ) {
    return g_unicard.boot_srom ? 1 : 0;
}


int unicard_get_boot_srom_active ( void ) {
    return g_unicard.boot_srom_active ? 1 : 0;
}


void unicard_set_net_cable ( int cable ) {
    g_unicard.net_cable = cable ? 1 : 0;
    cfgelement_set_bool_value ( g_elm_net_cable, g_unicard.net_cable );
    unicard_net_host_set_cable ( g_unicard.net_cable );
}


int unicard_get_net_cable ( void ) {
    return g_unicard.net_cable ? 1 : 0;
}


int unicard_get_net_allow_loopback ( void ) {
    return g_unicard.net_allow_loopback ? 1 : 0;
}


/**
 * @brief Prvek INI pravidla sítě podle jména.
 * @param key `net_profile`, `net_allow` nebo `net_deny`.
 * @return Prvek, NULL = jiné jméno.
 */
static CFGELM *unicard_net_rule_elm ( const char *key ) {
    if ( !key ) return NULL;
    if ( !strcmp ( key, "net_profile" ) ) return g_elm_net_profile;
    if ( !strcmp ( key, "net_allow" ) ) return g_elm_net_allow;
    if ( !strcmp ( key, "net_deny" ) ) return g_elm_net_deny;
    return NULL;
}


/**
 * @brief Načte pravidla sítě z INI (start): migrace `net_allow_loopback`, rozbor, předání vrstvě hostitele.
 *
 * Migrace: `net_allow_loopback = 1` přidá do `net_allow` výjimku
 * `127.0.0.0/8:*` (pokud tam už není) a starý klíč vynuluje; při uložení
 * INI se zapíše nový stav a starý klíč už nic nezmění. Neplatná pravidla:
 * živá síť vypnutá (profil `off`), hlášení g_warning() se jménem klíče
 * a položky, texty v INI zůstanou (uživatel je opraví v GUI nebo v INI),
 * chybu vrací unicard_get_net_rules_error().
 * @pre Emu vlákno nebo init (před startem emulace); vrstva hostitele inicializovaná.
 */
static void unicard_net_rules_load ( void ) {
    if ( g_unicard.net_allow_loopback ) {
        const char *old = cfgelement_get_text_value ( g_elm_net_allow );
        char *trimmed = g_strstrip ( g_strdup ( old ? old : "" ) );
        if ( !strstr ( trimmed, UNICARD_NET_LOOPBACK_RULE ) ) {
            char *nv = trimmed[0] ? g_strdup_printf ( "%s, %s", trimmed, UNICARD_NET_LOOPBACK_RULE )
                : g_strdup ( UNICARD_NET_LOOPBACK_RULE );
            cfgelement_set_text_value ( g_elm_net_allow, nv );
            g_free ( nv );
        };
        g_free ( trimmed );
        g_message ( "Unicard: [UNICARD] net_allow_loopback = 1 migrated to net_allow %s", UNICARD_NET_LOOPBACK_RULE );
        g_unicard.net_allow_loopback = 0;
        cfgelement_set_bool_value ( g_elm_net_allow_loopback, 0 );
    };
    st_UNICARD_NET_POLICY_CFG cfg;
    char *err = NULL;
    g_free ( s_net_rules_error );
    s_net_rules_error = NULL;
    if ( unicard_net_policy_cfg_parse ( cfgelement_get_text_value ( g_elm_net_profile ),
                                        cfgelement_get_text_value ( g_elm_net_allow ),
                                        cfgelement_get_text_value ( g_elm_net_deny ), &cfg, &err ) != 0 ) {
        g_warning ( "Unicard: %s; the live network is off until the rules are fixed", err );
        s_net_rules_error = err;
        unicard_net_policy_cfg_default ( &cfg );
        cfg.profile = UNICARD_NET_PROFILE_OFF;
    };
    unicard_net_host_set_policy ( &cfg );
}


static int unicard_set_net_rule_locked ( CFGELM *elm, const char *key, const char *value, char **err );


int unicard_set_net_rule ( const char *key, const char *value, char **err ) {
    if ( err ) *err = NULL;
    CFGELM *elm = unicard_net_rule_elm ( key );
    if ( !elm ) return -2;
    /* Text prvku INI a chyba pravidel jsou vypůjčené ukazatele, které UI čte
     * pod zámkem stavu zařízení (menu, dialog pravidel): změna jen pod ním
     * (zásah z menu ho drží, MCP ho tu vezme). */
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    int res = unicard_set_net_rule_locked ( elm, key, value, err );
    if ( took_lock ) device_state_unlock ( );
    return res;
}


/**
 * @brief Tělo unicard_set_net_rule() pod zámkem stavu zařízení.
 * @param elm Prvek INI klíče.
 * @param key Klíč.
 * @param value Nová hodnota.
 * @param[out] err Chyba (jako unicard_set_net_rule()).
 * @return Jako unicard_set_net_rule().
 * @pre device_state_lock_held().
 */
static int unicard_set_net_rule_locked ( CFGELM *elm, const char *key, const char *value, char **err ) {
    const char *txt[3] = {
        cfgelement_get_text_value ( g_elm_net_profile ),
        cfgelement_get_text_value ( g_elm_net_allow ),
        cfgelement_get_text_value ( g_elm_net_deny ),
    };
    txt[( elm == g_elm_net_profile ) ? 0 : ( elm == g_elm_net_allow ) ? 1 : 2] = value ? value : "";
    st_UNICARD_NET_POLICY_CFG cfg;
    char *e = NULL;
    if ( unicard_net_policy_check_key ( key, value, &e ) != 0 ) {
        if ( err ) *err = e;
        else g_free ( e );
        return -1;
    };
    /* Ostatní klíče mohou být neplatné z INI (síť vypnutá při startu):
     * změna platí, až bude platný celek; do té doby síť zůstane vypnutá. */
    int whole = unicard_net_policy_cfg_parse ( txt[0], txt[1], txt[2], &cfg, &e );
    char *nv = g_strstrip ( g_strdup ( value ? value : "" ) );
    cfgelement_set_text_value ( elm, nv );
    g_free ( nv );
    g_free ( s_net_rules_error );
    s_net_rules_error = NULL;
    if ( whole != 0 ) {
        s_net_rules_error = e;
        unicard_net_policy_cfg_default ( &cfg );
        cfg.profile = UNICARD_NET_PROFILE_OFF;
    };
    unicard_net_host_set_policy ( &cfg );
    return 0;
}


const char *unicard_get_net_rule ( const char *key ) {
    CFGELM *elm = unicard_net_rule_elm ( key );
    if ( !elm ) return NULL;
    const char *v = cfgelement_get_text_value ( elm );
    return v ? v : "";
}


const char *unicard_get_net_rules_error ( void ) {
    return s_net_rules_error;
}


unsigned unicard_get_sd_min_free_mb ( void ) {
    return g_unicard.sd_min_free_mb;
}


void unicard_set_sd_min_free_mb ( unsigned mb ) {
    if ( mb > UNICARD_SD_MIN_FREE_MB_MAX ) mb = UNICARD_SD_MIN_FREE_MB_MAX;
    g_unicard.sd_min_free_mb = mb;
    if ( g_elm_sd_min_free_mb ) cfgelement_set_unsigned_value ( g_elm_sd_min_free_mb, mb );
}


/**
 * @brief Nastavení DHCP z INI, nebo výchozí hodnoty.
 * @param out Výstup.
 * @param from_ini 1 = hodnoty prvků INI (neplatný text = výchozí), 0 = jen výchozí hodnoty.
 */
static void unicard_net_dhcp_read ( st_UNICARD_NET_DHCP *out, int from_ini ) {
    uint32_t v[UNICARD_DHCP_KEYS];
    for ( int i = 0; i < UNICARD_DHCP_KEYS; i++ ) {
        if ( !from_ini || !s_dhcp_keys[i].elm
             || !unicard_net_host_parse_ipv4 ( cfgelement_get_text_value ( s_dhcp_keys[i].elm ), &v[i] ) ) {
            (void) unicard_net_host_parse_ipv4 ( s_dhcp_keys[i].def, &v[i] );
        };
    };
    out->ip = v[0];
    out->netmask = v[1];
    out->gateway = v[2];
    out->dns = v[3];
    out->dns2 = v[4];
}


void unicard_get_net_dhcp ( st_UNICARD_NET_DHCP *out ) {
    if ( s_dhcp_override_on ) {
        *out = s_dhcp_override;
        return;
    };
    unicard_net_dhcp_read ( out, 1 );
}


void unicard_get_net_dhcp_ini ( st_UNICARD_NET_DHCP *out ) {
    unicard_net_dhcp_read ( out, 1 );
}


void unicard_get_net_dhcp_defaults ( st_UNICARD_NET_DHCP *out ) {
    unicard_net_dhcp_read ( out, 0 );
}


void unicard_set_net_dhcp_override ( const st_UNICARD_NET_DHCP *d ) {
    if ( d ) s_dhcp_override = *d;
    s_dhcp_override_on = d ? 1 : 0;
}


int unicard_test_readonly ( void ) {
    return g_unicard.readonly ? 1 : 0;
}


void unicard_warn_readonly_blocked ( void ) {
    if ( !g_unicard_ro_warned ) {
        g_warning ( "Unicard SD is read-only: write attempts blocked. Further warnings suppressed for this session." );
        g_unicard_ro_warned = 1;
    }
}














void unicard_fdc_mount ( uint8_t drive_id, char *filepath ) {
    /* Směruj na FDC řadič spravovaný Unicard API. Pokud je managed_fdc
     * NONE, příkaz se nepropaguje (no-op). Vložení a vysunutí jde stejnou
     * cestou jako u modulů uc3 (unicard_fdc_mount_host(), E24b G4): INI drží
     * obraz uživatele, karta mechaniku drží a odpojení karty ji vrátí. */
    if ( !unicard_managed_fdc_instance ( ) ) {
        return;
    }

    if ( filepath[0] != 0x00 ) {
        char *full_filepath = unicard_jail_resolve ( filepath );
        if ( !full_filepath ) {
            /* jail escape - warning už vystavil unicard_jail_resolve. */
            return;
        }

        if ( !g_file_test ( full_filepath, G_FILE_TEST_EXISTS ) ) {
            char *full_filepath_locale = baseui_tools_file_name_locale_from_utf8 ( full_filepath );
            fprintf ( stderr, "%s():%d - File not exists '%s'\n", __func__, __LINE__, full_filepath_locale );
            baseui_tools_mem_free ( full_filepath_locale );
        } else {
            ( void ) unicard_fdc_mount_host ( drive_id, full_filepath );
        };
        baseui_tools_mem_free ( full_filepath );
    } else {
        ( void ) unicard_fdc_mount_host ( drive_id, NULL );
    };
}

/**
 * @brief Mechanika řadiče FDC, kterou drží karta (E24 F1 až F3).
 *
 * Vlastnictví je vázané na konkrétní řadič a mechaniku, ne na volbu
 * Managed FDC: přepnutí volby za připojené karty vlastnictví nemění,
 * vrácení i Read-only SD míří na řadič, do kterého karta zasáhla.
 * Platí, jen dokud mechanika drží to, co do ní karta dala (unicard_card_fdc_valid()):
 * vložení i vysunutí uživatelem (menu, MCP, zkratka) je výslovný přechod
 * a mechanika pak patří uživateli. Snapshot vložená média nemění, a proto
 * vlastnictví nenese; po načtení platí dál, dokud sedí se skutečným
 * médiem (F2).
 *
 * Invarianty: `fdc` == NULL znamená, že karta mechaniku nedrží (`has_image`
 * 0, `id` prázdná); `has_image` 1 jen s `id` obrazu, který karta vložila
 * (fdc_mount_dskfile_keep_cfg(), mechanika má `cfg_keep`).
 */
typedef struct st_UNICARD_CARD_FDC {
    st_FDC *fdc;            /**< Řadič, ve kterém karta mechaniku drží; NULL = nedrží. */
    int has_image;          /**< 1 = karta vložila obraz `id`, 0 = karta mechaniku vyprázdnila. */
    st_FDC_FILEID id;       /**< Identita obrazu karty (fdc_fileid.h), jen při `has_image`. */
} st_UNICARD_CARD_FDC;

/** @brief Mechaniky 0 až 3 držené kartou (index = číslo mechaniky). */
static st_UNICARD_CARD_FDC s_card_fdc[FDC_NUM_DRIVES];


/**
 * @brief Zapomene vlastnictví mechaniky kartou (médium se nemění).
 * @param drive_id Mechanika (0..3).
 * @post `s_card_fdc[drive_id]` prázdné, identita uvolněná.
 */
static void unicard_card_fdc_forget ( unsigned drive_id ) {
    st_UNICARD_CARD_FDC *o = &s_card_fdc[drive_id];
    fdc_fileid_clear ( &o->id );
    o->fdc = NULL;
    o->has_image = 0;
}


/**
 * @brief Drží karta mechaniku ještě? (porovnání se skutečným médiem)
 *
 * Karta mechaniku drží, dokud je v ní obraz, který tam karta vložila
 * (vložený s `cfg_keep`, tentýž soubor podle identity), nebo dokud zůstává
 * prázdná, když ji karta vyprázdnila. Jinak do mechaniky zasáhl uživatel
 * (vložení, vysunutí) a vlastnictví se zapomene.
 * @param drive_id Mechanika (0..3).
 * @return 1 karta mechaniku drží, 0 ne (i nikdy nedržela).
 * @post Při 0 je vlastnictví zapomenuté (unicard_card_fdc_forget()).
 */
static int unicard_card_fdc_valid ( unsigned drive_id ) {
    st_UNICARD_CARD_FDC *o = &s_card_fdc[drive_id];
    if ( !o->fdc ) return 0;
    const st_FDDrive *drv = &o->fdc->drive[drive_id];
    int ok;
    if ( o->has_image ) {
        ok = drv->mounted && drv->file_backed && drv->cfg_keep && fdc_fileid_same ( &drv->fileid, &o->id );
    } else {
        ok = !drv->mounted;
    };
    if ( !ok ) unicard_card_fdc_forget ( drive_id );
    return ok;
}


/**
 * @brief Uloží změny obrazu, který do mechaniky vložila karta, před jeho zavřením (rc-save2 F3).
 *
 * Karta obraz vkládá s režimem úložiště podle nastavení mechaniky: v režimu
 * cached drží změny v paměti a zavření (MOUNT jiného obrazu, UNMOUNT,
 * vypnutí karty) je ukládá. Dřív se zavřel bez kontroly a změny, které
 * nešlo uložit, se ztratily. Obraz přehrávání vstupů (`file_backed` 0)
 * do souboru nepatří.
 * @param drive_id Mechanika (0..3).
 * @return 1 = obraz smí zavřít (karta mechaniku nedrží, drží ji prázdnou,
 *         změny uložené, zahozené se souhlasem nebo žádné), 0 = změny nejde
 *         uložit (obraz zůstává; odmítnutí zásahu nastaví volající).
 * @pre Emu vlákno.
 */
static int unicard_card_fdc_save_before_release ( unsigned drive_id ) {
    if ( !unicard_card_fdc_valid ( drive_id ) || !s_card_fdc[drive_id].has_image ) return 1;
    st_FDC *fdc = s_card_fdc[drive_id].fdc;
    if ( !fdc->drive[drive_id].file_backed ) return 1;
    return fdc_drive_save_before_release ( fdc, drive_id ) ? 1 : 0;
}


void unicard_release_allow ( st_MEDIA_UNSAVED_ALLOW *allow ) {
    if ( !allow ) return;
    /* Quick Disk uživatele: zapnutí karty ho může převzít */
    if ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_IMAGE && g_qdisk.handler_valid )
        media_unsaved_allow_add ( allow, MEDIA_UNSAVED_KIND_QD, 0, media_unsaved_generation ( MEDIA_UNSAVED_KIND_QD, 0 ) );
    /* obrazy karty v mechanikách FDD: vypnutí je zavře */
    for ( unsigned d = 0; d < FDC_NUM_DRIVES; d++ ) {
        if ( !unicard_card_fdc_valid ( d ) || !s_card_fdc[d].has_image ) continue;
        const int no = FDC_GLOBAL_DRIVE_NO ( s_card_fdc[d].fdc->index, d );
        media_unsaved_allow_add ( allow, MEDIA_UNSAVED_KIND_FDD, no, media_unsaved_generation ( MEDIA_UNSAVED_KIND_FDD, no ) );
    };
}


/**
 * @brief Uloží změny všech obrazů, které drží karta (před vypnutím karty).
 * @return 1 = všechny obrazy karty smí zavřít, 0 = některý má změny, které
 *         nejde uložit (řádek na stderr; dříve uložené zůstanou uložené).
 * @pre Emu vlákno.
 */
static int unicard_card_fdc_save_all ( void ) {
    for ( unsigned d = 0; d < FDC_NUM_DRIVES; d++ ) {
        if ( !unicard_card_fdc_save_before_release ( d ) ) {
            fprintf ( stderr, "Unicard: the card stays connected: the card disk in FDD %u has changes that cannot be saved\n", d );
            return 0;
        };
    };
    return 1;
}


/**
 * @brief Vrátí mechaniku, kterou karta drží, uživateli (obraz z INI, jinak prázdná).
 *
 * Řadič je ten, ve kterém karta mechaniku drží, ne aktuální Managed FDC
 * (F1). Mechanika, do které mezitím zasáhl uživatel, se nemění (F3).
 * Do historie médií se nezapisuje. Vrácení je nové vložení
 * (fdc_mount_dskfile_ex() bez atributů mechaniky, ne fdc_drive_reopen()):
 * i když INI ukazuje na tentýž soubor jako obraz karty, mechanika pak patří
 * uživateli (`cfg_keep` 0, otevřená podle jeho nastavení, E24b G1). Když
 * obraz uživatele chybí nebo nejde otevřít, mechanika zůstane prázdná a INI
 * se nezmění (E24c E).
 * @param drive_id Mechanika (0..3).
 * @pre Emu vlákno pod device_state_lock().
 * @post Karta mechaniku nedrží.
 */
static void unicard_card_fdc_give_back ( unsigned drive_id ) {
    if ( !unicard_card_fdc_valid ( drive_id ) ) return;
    st_FDC *fdc = s_card_fdc[drive_id].fdc;
    const char *path = NULL;
    CFGMOD *m = g_cfgmain ? cfgroot_get_module_by_name ( g_cfgmain, (char*) fdc_cfg_section_name ( fdc ) ) : NULL;
    CFGELM *e = m ? cfgmodule_get_element_by_name ( m, (char*) fdc_dskpath_keyname ( fdc, drive_id ) ) : NULL;
    if ( e ) path = cfgelement_get_text_value ( e );
    char *dup = ( path && path[0] ) ? g_strdup ( path ) : NULL;
    /* Ochrana po přehrání záznamu platí pro mechaniku dál, vrácení není zásah
     * uživatele. Karta mezitím mohla mechaniku vysunout, proto nestačí příznak mechaniky. */
    const unsigned protect = ( fdc_drive_replay_protected ( fdc, drive_id ) || replay_media_protect_wanted ( ) )
                             ? FDC_MOUNT_REPLAY_PROTECT : 0u;
    unicard_card_fdc_forget ( drive_id );
    recent_media_suspend ( );
    if ( dup ) {
        /* obraz uživatele, který chybí nebo nejde otevřít: mechanika zůstane
         * prázdná, INI uživatele se nezmění (E24c E) */
        fdc_mount_dskfile_ex ( fdc, drive_id, dup, FDC_MOUNT_INI_KEEP_ON_FAIL | protect );
    } else {
        fdc_umount_keep_cfg ( fdc, drive_id );
    };
    recent_media_resume ( );
    g_free ( dup );
}


int unicard_fdc_mount_host ( uint8_t drive_id, const char *host_path ) {
    st_FDC *fdc = unicard_managed_fdc_instance ( );
    if ( !fdc || s_unicard_exiting || drive_id >= FDC_NUM_DRIVES ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    /* Mechanika uživatele (karta ji v tomto řadiči nedrží): vysunutí nebo
     * výměna obrazu kartou nejdřív uloží jeho změny; když to nejde, karta
     * mechaniku nepřevezme a změny zůstanou (media-unsaved M1). Totéž
     * u obrazu, který tam vložila karta (režim cached podle nastavení
     * mechaniky; rc-save2 F3, dřív se zavřel bez kontroly): mechanika
     * zůstane beze změny. */
    const int card_holds = ( s_card_fdc[drive_id].fdc == fdc ) && unicard_card_fdc_valid ( drive_id );
    if ( card_holds ? !unicard_card_fdc_save_before_release ( drive_id )
                    : !fdc_drive_save_before_release ( fdc, drive_id ) ) {
        fprintf ( stderr, "Unicard: MOUNT of FDD %u refused: the disk in the drive has changes that cannot be saved\n",
                  (unsigned) drive_id );
        if ( took_lock ) device_state_unlock ( );
        return -1;
    };
    /* jednotka karty se přestěhovala na jiný řadič (změna Managed FDC):
     * na dosavadním dostane mechaniku zpět uživatel (F1) */
    if ( s_card_fdc[drive_id].fdc && s_card_fdc[drive_id].fdc != fdc ) unicard_card_fdc_give_back ( drive_id );
    unicard_card_fdc_forget ( drive_id );
    if ( host_path && host_path[0] ) {
        /* Vložení firmwarem karty nedělá uživatel emulátoru: do historie médií
         * se nezapisuje a INI drží obraz uživatele (unicard_host_fdc_release()). */
        recent_media_suspend ( );
        /* Read-only SD: obraz v paměti, zápisy programu na SD nejdou
         * (program ochranu nevidí, karta obraz otevřela jen pro čtení) */
        /* Ochrana po přehrání záznamu zůstává: kartu řídí program, ne uživatel.
         * Platí i pro mechaniku, kterou program předtím vysunul. */
        const unsigned protect = ( fdc_drive_replay_protected ( fdc, drive_id )
                                   || ( !fdc->drive[drive_id].mounted && replay_media_protect_wanted ( ) ) )
                                 ? FDC_MOUNT_REPLAY_PROTECT : 0u;
        fdc_mount_dskfile_ex ( fdc, drive_id, (char*) host_path,
                               FDC_MOUNT_KEEP_CFG | ( g_unicard.readonly ? FDC_MOUNT_DISCARD : 0u ) | protect );
        recent_media_resume ( );
        const st_FDDrive *drv = &fdc->drive[drive_id];
        s_card_fdc[drive_id].fdc = fdc;
        s_card_fdc[drive_id].has_image = ( drv->mounted && drv->file_backed && drv->cfg_keep ) ? 1 : 0;
        if ( s_card_fdc[drive_id].has_image ) {
            fdc_fileid_init ( &s_card_fdc[drive_id].id, drv->filename );
        } else {
            /* Obraz karty nejde otevřít (není platný DSK): mechanika patří
             * zase uživateli jako po nepovedeném MOUNT (E24b G2, E24c D);
             * karta ji drží prázdnou (has_image 0), vrácení to ověří. */
            unicard_card_fdc_give_back ( drive_id );
        };
    } else {
        fdc_umount_keep_cfg ( fdc, drive_id );
        s_card_fdc[drive_id].fdc = fdc;
    };
    if ( took_lock ) device_state_unlock ( );
    return 1;
}


int unicard_host_fdc_release ( uint8_t drive_id ) {
    if ( s_unicard_exiting || drive_id >= FDC_NUM_DRIVES ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    unicard_card_fdc_give_back ( drive_id );
    if ( took_lock ) device_state_unlock ( );
    return 1;
}


/**
 * @brief Vrátí uživateli všechny mechaniky, které karta drží (odpojení karty, změna firmwaru).
 *
 * Nezávisí na stavu modulu (`fdc_owned` ze snapshotu se může lišit od
 * toho, co je v mechanikách, F2): rozhoduje vlastnictví na straně
 * hostitele ověřené proti skutečnému médiu.
 * @pre Emu vlákno.
 */
static void unicard_host_fdc_release_all ( void ) {
    for ( uint8_t d = 0; d < FDC_NUM_DRIVES; d++ ) ( void ) unicard_host_fdc_release ( d );
}


/** @brief Obraz Quick Disku karty (unicard_host_qd_attach()), NULL = žádný. */
static char *s_card_qd_path = NULL;

/**
 * @brief Mechanika karty drží médium bez souboru (unicard_host_qd_no_medium()).
 *
 * [0] hlavní mechanika, [1] druhá. Ruší ho každé vložení obrazu do téže
 * mechaniky (attach, výměna, synchronizace po snapshotu).
 */
static uint8_t s_card_qd_nomedia[2] = { 0, 0 };

/** @brief Jméno média bez souboru v mechanice (pole `filename`). */
#define UNICARD_QD_NO_MEDIUM_LABEL "[unicard:no-medium]"


int unicard_card_qd_discard ( void ) {
    return ( UNICARD_TEST_IS_CONNECTED && g_unicard.fw && g_unicard.readonly ) ? 1 : 0;
}


const char* unicard_card_qd_path ( void ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return NULL;
    return s_card_qd_path;
}


void unicard_card_qd_path_set ( const char *host_path ) {
    g_free ( s_card_qd_path );
    s_card_qd_path = ( host_path && host_path[0] ) ? g_strdup ( host_path ) : NULL;
}


/**
 * @brief Přehrání záznamu: vrátí jméno obrazu QD ze záznamu, je-li to tentýž soubor vůči kořeni SD.
 *
 * Otisk stavu nese pole `filename` mechaniky (úplnou cestu). Obraz karty se
 * při přehrání vkládá z kořene SD přehrávání; když jméno ze záznamu končí
 * stejnou cestou relativní ke kořeni SD, vrátí se jméno ze záznamu (stejně
 * jako u zavaděče, unicard_reset()).
 * @param old Jméno ze záznamu (může být NULL).
 */
static void unicard_qd_keep_recorded_name ( const char *old ) {
    if ( !old || !old[0] ) return;
    const char *root = unicard_get_sd_root_dirpath ( );
    size_t rl = root ? strlen ( root ) : 0;
    const char *now = g_qdisk.filename;
    if ( !rl || strncmp ( now, root, rl ) != 0 ) return;
    const char *rel = now + rl;
    size_t nl = strlen ( rel ), ol = strlen ( old );
    if ( !nl || ol < nl || strcmp ( old + ol - nl, rel ) != 0 ) return;
    g_strlcpy ( g_qdisk.filename, old, sizeof ( g_qdisk.filename ) );
}


int unicard_host_qd_attach ( const char *host_path ) {
    if ( s_unicard_exiting || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return 0;
    const int had_card_qd = unicard_card_qd_path ( ) ? 1 : 0;
    int user_holds = 0;
    unicard_card_qd_path_set ( host_path );
    s_card_qd_nomedia[0] = 0;
    char *old = ( g_replay_mode == REPLAY_MODE_PLAYING ) ? g_strdup ( g_qdisk.filename ) : NULL;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    recent_media_suspend ( );
    if ( unicard_qd_loader_mode ( ) ) {
        /* Firmware se zavaděčem na Quick Disku: mechanika je typu UNICARD
         * (zavaděč); obraz karty má přednost, bez něj zase zavaděč (qdisk_open()).
         * Bez obrazu karty před i po (modul volá i při každém resetu MZ, uc3
         * 0.37 bez boot_srom) zůstává vložený zavaděč beze změny; znovu ho
         * vkládá unicard_reset(). Při přehrání zůstane jméno ze záznamu
         * (obraz karty i zavaděč `mzfloader.mzq` jsou pod kořenem SD). */
        if ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) {
            if ( s_card_qd_path || had_card_qd ) {
                const int protect = unicard_qd_replay_protect ( );
                qdisk_reopen ( );
                if ( protect ) qdisk_set_replay_protect ( 1 );
                unicard_qd_keep_recorded_name ( old );
            };
        } else {
            /* Mechanika není zavaděč karty: zapnutí karty ji převzalo
             * (unicard_qd_card_take()), takže ji přepnul uživatel (menu,
             * MCP) a drží ji do příštího zapnutí karty jako u zavaděče SROM.
             * Obraz karty v mechanice není (výsledek 0, MOUNT 5 chybou;
             * E24b G3, dřív 1 s obrazem uživatele v mechanice). */
            user_holds = 1;
        };
    } else if ( unicard_qd_user_took ( ) ) {
        /* Zavaděč SROM: uživatel po převzetí kartou zvolil Quick Disk sám
         * (menu, MCP; E24 F4). Jeho volba platí do příštího zapnutí karty:
         * reset MZ, výměna strany ani MOUNT 5 mechaniku zpět nevezmou,
         * obraz karty v mechanice není (výsledek 0). Cesta karty zůstává
         * (stav modulu, snapshot). */
        user_holds = 1;
    } else if ( s_card_qd_path ) {
        /* INI drží typ a připojení Quick Disku uživatele, ne obraz karty.
         * Obraz uživatele se změnami, které nejde uložit, karta nepřevezme:
         * mechanika zůstane uživateli a MOUNT 5 skončí chybou jako při
         * volbě uživatele (rc-save2 F3). */
        if ( unicard_qd_card_take ( ) ) {
            unicard_qd_keep_recorded_name ( old );
        } else {
            user_holds = 1;
        };
    } else if ( had_card_qd ) {
        /* obraz karty skončil: Quick Disk zpět uživateli */
        unicard_qdisk_leave_boot_loader ( );
    } else if ( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) {
        /* zavaděč `mzfloader.mzq`, který uživatel zvolil v menu Quick Disku
         * i se zavaděčem SROM (E18), zůstává */
    } else {
        unicard_qdisk_leave_boot_loader ( );
    };
    recent_media_resume ( );
    if ( took_lock ) device_state_unlock ( );
    g_free ( old );
    return ( !user_holds && s_card_qd_path && QDISK_TEST_CONNECTED && ( g_qdisk.status & QDSTS_IMG_READY ) ) ? 1 : 0;
}


int unicard_host_qd_aux_attach ( const char *host_path ) {
    if ( s_unicard_exiting ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    int ok = 0;
    s_card_qd_nomedia[1] = 0;
    if ( host_path && host_path[0] && UNICARD_TEST_IS_CONNECTED && g_unicard.fw ) {
        ok = ( 0 == qdisk_aux_open_ex ( host_path, g_unicard.readonly ) ) ? 1 : 0;
    } else {
        qdisk_aux_close ( );
    };
    if ( took_lock ) device_state_unlock ( );
    return ok;
}


void unicard_host_qd_aux_state_put ( GByteArray *out ) {
    st_QDISK_SIO_STATE st;
    qdisk_aux_sio_state_get ( &st );
    unicard_state_put_u8 ( out, (uint8_t) qdisk_aux_is_ready ( ) );
    unicard_state_put_bytes ( out, st.reg_addr, sizeof ( st.reg_addr ) );
    unicard_state_put_bytes ( out, st.wreg, sizeof ( st.wreg ) );
    unicard_state_put_bytes ( out, st.rreg, sizeof ( st.rreg ) );
    unicard_state_put_u8 ( out, st.status );
    unicard_state_put_u32 ( out, st.image_position );
    unicard_state_put_u16 ( out, st.out_crc16 );
}


int unicard_host_qd_aux_state_get ( struct st_UNICARD_STATE_R *r ) {
    st_QDISK_SIO_STATE st;
    memset ( &st, 0x00, sizeof ( st ) );
    int ready = unicard_state_get_u8 ( r ) ? 1 : 0;
    unicard_state_get_bytes ( r, st.reg_addr, sizeof ( st.reg_addr ) );
    unicard_state_get_bytes ( r, st.wreg, sizeof ( st.wreg ) );
    unicard_state_get_bytes ( r, st.rreg, sizeof ( st.rreg ) );
    st.status = unicard_state_get_u8 ( r );
    st.image_position = unicard_state_get_u32 ( r );
    st.out_crc16 = unicard_state_get_u16 ( r );
    if ( r->err ) return 0;
    if ( ready && qdisk_aux_is_ready ( ) ) {
        const bool took_lock = !device_state_lock_held ( );
        if ( took_lock ) device_state_lock ( );
        qdisk_aux_sio_state_set ( &st );
        if ( took_lock ) device_state_unlock ( );
    };
    return ready;
}

void unicard_host_qd_aux_track_put ( GByteArray *out ) {
    st_QDISK_TRACK_IO t;
    qdisk_aux_track_io_get ( &t );
    unicard_state_put_u64 ( out, t.tx_time );
    unicard_state_put_u64 ( out, t.rx_time );
    unicard_state_put_u8 ( out, t.tx_mode );
    unicard_state_put_u8 ( out, t.rx_run );
    unicard_state_put_u16 ( out, t.tx_crc );
    unicard_state_put_u8 ( out, t.tx_crc_pending );
    unicard_state_put_u8 ( out, t.tx_sync_next );
    unicard_state_put_u16 ( out, t.rx_crc );
    unicard_state_put_u8 ( out, t.rx_last );
    unicard_state_put_u8 ( out, t.rx_have_last );
}


void unicard_host_qd_aux_track_get ( struct st_UNICARD_STATE_R *r ) {
    st_QDISK_TRACK_IO t;
    memset ( &t, 0x00, sizeof ( t ) );
    int ok = 0;
    if ( r ) {
        t.tx_time = unicard_state_get_u64 ( r );
        t.rx_time = unicard_state_get_u64 ( r );
        const uint8_t mode = unicard_state_get_u8 ( r );
        t.tx_mode = ( mode <= QDISK_TX_SYNC ) ? mode : QDISK_TX_OFF;
        t.rx_run = unicard_state_get_u8 ( r ) ? 1 : 0;
        t.tx_crc = unicard_state_get_u16 ( r );
        const uint8_t pend = unicard_state_get_u8 ( r );
        t.tx_crc_pending = ( pend <= 2 ) ? pend : 0;
        t.tx_sync_next = unicard_state_get_u8 ( r ) ? 1 : 0;
        t.rx_crc = unicard_state_get_u16 ( r );
        t.rx_last = unicard_state_get_u8 ( r );
        t.rx_have_last = unicard_state_get_u8 ( r ) ? 1 : 0;
        ok = !r->err;
    };
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    qdisk_aux_track_io_set ( ok ? &t : NULL );
    if ( took_lock ) device_state_unlock ( );
}


int unicard_host_qd_state_sync ( const char *host_path ) {
    unicard_card_qd_path_set ( host_path );
    if ( s_unicard_exiting || !host_path || !host_path[0] || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return 0;
    if ( !( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) ) return 0;
    /* Jen obraz ze souboru: obraz z paměti (přehrání záznamu vstupů,
     * `replay_image`, nebo náhradní zavaděč) i prázdnou mechaniku nechat.
     * Tentýž soubor (podle identity, ne podle jména: při načtení snapshotu
     * záznamu vstupů nese `filename` jméno ze záznamu) = nic. Prázdná
     * mechanika dostane obraz karty jen tehdy, když stav kartu zapíná
     * (s_qd_sync_fill_empty): snapshot s kartou načtený bez připojené karty
     * otevřel Quick Disk typu UNICARD dřív, než se karta připojila, a nic
     * nevložil (E24b, zúženo v E24c C). */
    if ( !s_card_qd_nomedia[0] ) {
        if ( !g_qdisk.handler_valid ) {
            if ( !s_qd_sync_fill_empty ) return 0;
        } else {
            if ( !g_qdisk.file_backed ) return 0;
            st_FDC_FILEID id;
            fdc_fileid_init ( &id, host_path );
            bool same = fdc_fileid_same ( &id, &g_qdisk.fileid );
            fdc_fileid_clear ( &id );
            if ( same ) return 0;
        };
    };
    /* Médium bez souboru (unicard_host_qd_no_medium()): stav snapshotu ho
     * nemá, obraz se vloží znovu. */
    /* Poloha hlavy a synchronizace patří stavu mechaniky (snapshot Quick
     * Disku se načítá dřív), vložení obrazu je nesmí změnit. */
    unsigned pos = g_qdisk.image_position;
    int sts = g_qdisk.status & ( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC );
    unicard_host_qd_attach ( host_path );
    if ( g_qdisk.status & QDSTS_IMG_READY ) {
        g_qdisk.image_position = pos;
        g_qdisk.status = ( g_qdisk.status & ~( QDSTS_HEAD_HOME | QDSTS_IMG_SYNC ) ) | sts;
    }
    return 1;
}


int unicard_host_qd_swap ( const char *host_path ) {
    if ( !host_path || !host_path[0] ) return 0;
    /* Při přehrání: předpona jména ze záznamu (kořen SD záznamu) ke staré
     * cestě karty relativně ke kořeni SD přehrání. */
    char *prefix = NULL;
    if ( g_replay_mode == REPLAY_MODE_PLAYING && s_card_qd_path ) {
        const char *root = unicard_get_sd_root_dirpath ( );
        size_t rl = root ? strlen ( root ) : 0;
        if ( rl && 0 == strncmp ( s_card_qd_path, root, rl ) ) {
            const char *rel = s_card_qd_path + rl;
            size_t nl = strlen ( rel ), ol = strlen ( g_qdisk.filename );
            if ( nl && ol >= nl && 0 == strcmp ( g_qdisk.filename + ol - nl, rel ) )
                prefix = g_strndup ( g_qdisk.filename, ol - nl );
        }
    }
    int ok = unicard_host_qd_attach ( host_path );
    if ( ok && prefix ) {
        const char *root = unicard_get_sd_root_dirpath ( );
        size_t rl = root ? strlen ( root ) : 0;
        if ( rl && 0 == strncmp ( g_qdisk.filename, root, rl ) ) {
            char *name = g_strconcat ( prefix, g_qdisk.filename + rl, NULL );
            g_strlcpy ( g_qdisk.filename, name, sizeof ( g_qdisk.filename ) );
            g_free ( name );
        }
    }
    g_free ( prefix );
    return ok;
}


int unicard_host_qd_aux_swap ( const char *host_path ) {
    if ( s_unicard_exiting || !host_path || !host_path[0] || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    st_QDISK_SIO_STATE st;
    qdisk_aux_sio_state_get ( &st );
    s_card_qd_nomedia[1] = 0;
    int ok = ( 0 == qdisk_aux_open_ex ( host_path, g_unicard.readonly ) ) ? 1 : 0;
    if ( ok ) {
        st.status = QDSTS_HEAD_HOME;
        st.image_position = 0;
        qdisk_aux_sio_state_set ( &st );
    };
    if ( took_lock ) device_state_unlock ( );
    return ok;
}


uint8_t* unicard_host_qd_medium_copy ( int aux, uint32_t *size, uint32_t *pos ) {
    if ( size ) *size = 0;
    if ( pos ) *pos = 0;
    if ( s_unicard_exiting || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return NULL;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    uint8_t *data = qdisk_card_medium_copy ( aux ? 1 : 0, size, pos );
    if ( took_lock ) device_state_unlock ( );
    return data;
}


uint32_t unicard_host_qd_head_pos ( int aux ) {
    if ( !aux ) return g_qdisk.image_position;
    st_QDISK_SIO_STATE st;
    qdisk_aux_sio_state_get ( &st );
    return st.image_position;
}


int unicard_host_qd_no_medium ( int aux, const uint8_t *data, uint32_t size ) {
    if ( s_unicard_exiting || !data || !size || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return 0;
    aux = aux ? 1 : 0;
    if ( !aux && !( QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    /* hlavní mechanika: cesta karty zůstává (výměna obrazu a motor dál
     * jdou kartě, unicard_qd_wr5b()) */
    if ( !aux && !s_card_qd_path ) unicard_card_qd_path_set ( UNICARD_QD_NO_MEDIUM_LABEL );
    int ok = qdisk_card_open_buffer ( aux, data, size, UNICARD_QD_NO_MEDIUM_LABEL );
    s_card_qd_nomedia[aux] = ok ? 1 : 0;
    if ( took_lock ) device_state_unlock ( );
    return ok;
}


void unicard_host_media_discard ( void ) {
    if ( s_unicard_exiting || !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    if ( s_card_qd_path && QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD && g_qdisk.file_backed ) {
        ( void ) qdisk_card_to_discard ( 0 );
    };
    if ( qdisk_aux_is_ready ( ) ) ( void ) qdisk_card_to_discard ( 1 );
    /* jen mechaniky, které karta skutečně drží, v jejich řadiči (F1, F3) */
    for ( unsigned i = 0; i < FDC_NUM_DRIVES; i++ ) {
        if ( unicard_card_fdc_valid ( i ) && s_card_fdc[i].has_image ) ( void ) fdc_drive_set_discard ( s_card_fdc[i].fdc, i );
    };
#if CFG_HWEXT_HAVE_RAMDISK
    if ( g_ramdisk.std.ext_filepath ) ramdisk_std_set_external_discard ( 1 );
#endif
    if ( took_lock ) device_state_unlock ( );
}


void unicard_qd_wr5b ( int aux, uint8_t wr5 ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->qd_wr5b ) return;
    if ( !aux && !( s_card_qd_path && QDISK_TEST_CONNECTED && QDISK_TEST_TYPE_UNICARD ) ) return;
    g_unicard.fw->qd_wr5b ( wr5 );
}


void unicard_on_screen_done ( void ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw || !g_unicard.fw->frame ) return;
    g_unicard.fw->frame ( );
}


en_UNICARD_RKEY unicard_rkey_shell ( int clear, const uint8_t *codes, size_t count, size_t *added, unsigned *queued, unsigned *capacity ) {
    if ( !UNICARD_TEST_IS_CONNECTED || !g_unicard.fw ) return UNICARD_RKEY_NOT_CONNECTED;
    if ( !g_unicard.fw->rkey_shell ) return UNICARD_RKEY_NO_QUEUE;
    size_t a = 0;
    unsigned cap = 0;
    unsigned q = g_unicard.fw->rkey_shell ( clear ? 1 : 0, codes, count, &a, &cap );
    if ( added ) *added = a;
    if ( queued ) *queued = q;
    if ( capacity ) *capacity = cap;
    return UNICARD_RKEY_OK;
}


void unicard_host_ramdisk_writeback ( int single_page, unsigned timeout_frames ) {
#if CFG_HWEXT_HAVE_RAMDISK
    if ( s_unicard_exiting ) return;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    ramdisk_std_set_external_writeback ( single_page, timeout_frames );
    if ( took_lock ) device_state_unlock ( );
#else
    (void) single_page;
    (void) timeout_frames;
#endif
}


void unicard_host_ramdisk_bank ( uint8_t value ) {
#if CFG_HWEXT_HAVE_RAMDISK
    if ( s_unicard_exiting ) return;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    if ( g_ramdisk.std.ext_filepath ) ramdisk_std_write_byte ( 0xe9, value );
    if ( took_lock ) device_state_unlock ( );
#else
    (void) value;
#endif
}


void unicard_host_ramdisk_flush ( void ) {
#if CFG_HWEXT_HAVE_RAMDISK
    if ( s_unicard_exiting ) return;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    ramdisk_std_flush_external ( );
    if ( took_lock ) device_state_unlock ( );
#endif
}


int unicard_host_ramdisk_attach ( const char *host_path, unsigned mask, int readonly ) {
#if CFG_HWEXT_HAVE_RAMDISK
    if ( s_unicard_exiting ) return 0;
    const bool took_lock = !device_state_lock_held ( );
    if ( took_lock ) device_state_lock ( );
    int ok = 0;
    if ( host_path && host_path[0] && !readonly && !g_unicard.readonly && !ramdisk_writers_yielding ( )
         && ramdisk_writer_conflict ( RAMDISK_WRITER_EXT, host_path, 0 ) ) {
        /* Jeden zapisovatel na soubor (E25b): obraz, do kterého už zapisuje
         * jiné médium, karta nepřipojí (MOUNT 4 skončí chybou, dosavadní
         * overlay i médium uživatele zůstanou). Při načtení snapshotu
         * a startu z INI ustoupí médium uživatele (ramdisk_writers_sync()). */
        fprintf ( stderr, "Unicard: RAM disk image '%s' is written by another medium, not attached\n", host_path );
        /* stav nesmí být tichý: menu Unicard a periph_attach (E25c K2) */
        unicard_ramdisk_refused_set ( host_path );
    } else if ( host_path && host_path[0] ) {
        unicard_ramdisk_refused_set ( NULL );
        /* Read-only SD: obsah se mění jen v paměti, na SD nejde; overlay
         * soubor nedrží už od připojení (E25b) */
        ok = ramdisk_std_attach_external ( host_path, mask,
                                           readonly ? 1 : ( g_unicard.readonly ? RAMDISK_EXT_ATTACH_DISCARD : 0 ) );
    } else {
        /* 0 = obraz nejde uložit: odpojení dokončí ramdisk_on_screen_done()
         * po odloženém zápisu i s návratem MZ-1R18 uživateli (E21 R07) */
        unicard_ramdisk_refused_set ( NULL );
        ( void ) ramdisk_std_detach_external ( );
    };
    if ( took_lock ) device_state_unlock ( );
    return ok;
#else
    (void) host_path;
    (void) mask;
    (void) readonly;
    return 0;
#endif
}


/**
 * @brief Změna kořene SD bez úklidu souhlasu se zahozením (unicard_apply_sd_root()).
 * @param dirpath Adresář (NULL nebo "" = nic).
 * @pre Emu vlákno; `s_unicard_refused_unsaved` vynulovaný volajícím.
 */
static void unicard_apply_sd_root_core ( const char *dirpath ) {
    if ( dirpath == NULL || dirpath[0] == 0 ) return;

    /* Pokud uživatel vybral stejný adresář jako aktuální root, není co
     * dělat - vyhneme se zbytečnému disruptivnímu reconnectu (analogicky
     * early-return v unicard_set_fw). */
    char *cur_root = unicard_get_sd_root_dirpath ( );
    if ( cur_root && 0 == g_strcmp0 ( cur_root, dirpath ) ) {
        return;
    }

    /* On-the-fly změna SD root za běhu. Pokud je Unicard připojen,
     * provedeme force disconnect + reconnect - stejný vzor jako
     * unicard_set_fw. Disconnect (fw->disconnect) zavře otevřené file/dir
     * handles starého rootu, reconnect resetuje CWD na "/" (fw->connect ->
     * unicard_chdir) a re-armne QD boot loader z nového rootu.
     *
     * Bez reconnectu by živý engine zůstal viset na starém rootu
     * (otevřené handles míří do starého adresáře, CWD, QD loader armnutý
     * ze starého mzfloader.mzq). Když Unicard připojen není, jen uložíme
     * nový root - příští manuální Connect ho převezme. */
    int was_connected = UNICARD_TEST_IS_CONNECTED;
    if ( was_connected ) {
        /* vypnutí a nové zapnutí nesmí uvolnit médium se změnami, které
         * nejde uložit; jinak kořen SD zůstává (rc-save2 F3) */
        if ( !unicard_reconnect_save_before_release ( g_unicard.fw ) ) return;
        unicard_set_connected_core ( UNICARD_CONNECTION_DISCONNECTED );
        if ( UNICARD_TEST_IS_CONNECTED ) return;
    }

    char *dirdup = g_strdup ( dirpath );
    unicard_set_sd_root_dirpath ( dirdup );
    g_free ( dirdup );

    if ( was_connected ) {
        /* Pokud nový root ještě není inicializovaná SD (adresář neexistuje,
         * nebo existuje ale nemá {SD}/unicard/ runtime - typicky čerstvě
         * vybraný prázdný adresář), vytvoříme runtime stejně jako při
         * prvním startu. set_connected auto-init spouští jen když SAMOTNÝ
         * root adresář neexistuje; prázdný existující adresář by jinak
         * spadl do runtime-mismatch dialogu (NO_DIR) a Unicard by zůstala
         * odpojená. Inicializace fresh karty je bezpodmínečná, shodně se
         * startupem (chybějící root se vytvoří bez ohledu na runtime-check);
         * runtime-check nastavení řídí jen mismatch dialog pro EXISTUJÍCÍ
         * runtime jiné verze - ten necháme na set_connected. */
        char *root = unicard_get_sd_root_dirpath ( );
        int needs_init = ( !g_file_test ( root, G_FILE_TEST_IS_DIR ) )
                         || ( unicard_detect_runtime_fw ( NULL ) == UNICARD_RUNTIME_CHECK_NO_DIR );
        if ( needs_init ) {
            g_unicard.fw->runtime_install ( root );
        }
        unicard_set_connected_core ( UNICARD_CONNECTION_CONNECTED );
    }
}


void unicard_apply_sd_root ( const char *dirpath ) {
    s_unicard_refused_unsaved = 0;
    unicard_apply_sd_root_core ( dirpath );
    /* souhlas se zahozením jen pro médium, které se opravdu zavřelo (revize R3) */
    ( void ) media_unsaved_discard_keep_unreleased ( );
}


/**
 * @brief Callback výběru SD root adresáře.
 *
 * Běží v UI vlákně (file chooser při renderu), proto změnu jen zařadí
 * (unicard_request_set_sd_root()); unicard_apply_sd_root() provede emu
 * vlákno.
 *
 * @param fch Dialog (zničí se zde).
 */
static void unicard_ui_select_sd_root_directory_cb(baseui_fchooser_t *fch)
{
    if (fch == NULL)
    {
        return;
    };

    if (fch->state != BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        baseui_filechooser_destroy(fch);
        return;
    };

    if (fch->selected_path)
    {
        unicard_request_set_sd_root(fch->selected_path);
    };

    baseui_filechooser_destroy(fch);
}

void unicard_ui_select_sd_root_directory(void)
{
    baseui_fchooser_t *fch = baseui_filechooser_open_dir(BASEUI_FCHOOSER_CAT_SDCARD, _("Select SD root directory for Unicard"), NULL, NULL, unicard_get_sd_root_dirpath(), unicard_ui_select_sd_root_directory_cb, NULL);
    if (!fch) {
        fprintf(stderr, "%s(%d): filechooser error\n", __FILE__, __LINE__);
    }
}