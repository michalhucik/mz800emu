/*
 * File:   romdisk.c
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
 * @file romdisk.c
 * @brief ROM Disk (kontrakt v romdisk.h): porty, INI, převody starších nastavení.
 *
 * ## Převod starších INI (plán R1, rozhodnutí Michala 2026-12-06)
 *
 * - `[RAMDISK] mr1r18_type = ROM` s připojeným MZ-1R18: ramdisk.c ho při
 *   načtení INI změní na typ STANDARD (Unbacked) a cestu předá sem
 *   (ramdisk_take_legacy_rom_path()). Bez klíče `[ROMDISK] state` z toho
 *   vznikne ROM Disk CONNECTED se stejným souborem na bázi 0F8h.
 * - `[UNICARD] boot_srom = 1` bez klíče `[ROMDISK] state`: ROM Disk UNICARD
 *   a zároveň `[UNICARD] fdc_hide_empty = 1` (dřív karta s touto volbou
 *   skrývala i prázdnou mechaniku A před IPL; romdisk_unicard_ini_hook(),
 *   volá ho unicard_init()). Má přednost před
 *   převedeným typem ROM: dřív karta se zapnutou volbou podávala na 0F8h
 *   zavaděč před MZ-1R18. Soubor převedeného typu ROM zůstane zvolený.
 *
 * Klíč `[UNICARD] boot_srom` se dál ukládá se stejnou hodnotou jako stav
 * UNICARD (vzor `fw_version`): starší verze emulátoru s novým INI zavádějí
 * kartou stejně. Klíč `[ROMDISK] state` má přednost, když v INI je.
 *
 * ## Connected jen se souborem (plán R2, zadání Michala 2026-12-06)
 *
 * Bez obrazu čte IPL na 0F8h FFh, `@???RD` kazetu nenajde a IPL pokračuje
 * Quick Diskem (s kartou Unicard jejím zavaděčem), takže stav Connected bez
 * souboru zaváděl totéž co stav Unicard. Proto: romdisk_set_state() stav
 * Connected bez použitelného souboru odmítne, romdisk_set_file() s takovým
 * souborem Connected odpojí a romdisk_init() stav Connected z INI bez něj
 * změní na Disconnected (řádek na konzoli). Výjimkou je snapshot
 * (romdisk_snapshot_apply()), který obraz nemění.
 *
 * ## Rozbor podle pořadí IPL (plán R3)
 *
 * IPL zkouší řadič FDC (`@???FD`) dřív než ROM disk. romdisk_diagnose()
 * proto k rozboru obrazu doplní, zda IPL po resetu řadič FDC0 uvidí
 * (romdisk_ipl_fdc()); když ano, obraz nezavede (ROMDISK_IPL_FDC_FIRST).
 *
 * ## MZF s naším zavaděčem (plán R4)
 *
 * Volba `[ROMDISK] mzf_loader` (výchozí 0): MZF se převede na obraz se
 * zavaděčem (romdisk_image_from_mzf_loader()). Bez volby jako dosud;
 * MZF delší než 80A5h se pak odmítne s hlášením, které volbu nabídne.
 *
 * ## Změna báze jako jediná operace (etapa 3 předvydávací revize)
 *
 * Obraz se ze souboru nejdřív připraví do vlastní paměti
 * (romdisk_prepare_image()) a do živého stavu se převezme až po úspěchu
 * (romdisk_commit_image()). romdisk_set_base() tak při chybě opětovného
 * sestavení zavaděče nechá zařízení beze změny a chybu vrátí; dřív obraz
 * nejdřív vyprázdnila a chybu zahodila (Connected s délkou 0).
 *
 * ## Záznam vstupů (etapa 4 předvydávací revize)
 *
 * Obraz připojeného ROM disku nese záznam (`replay_media.c`, slot
 * `romdisk`). Přehrání uschová ROM disk hostitele (romdisk_replay_begin())
 * a nasadí obraz záznamu; romdisk_snapshot_apply() pak soubor nečte.
 * romdisk_replay_end() vrátí hostitele bez čtení souboru a bez zápisu do
 * INI. Úschova vlastní paměť obrazu i cesty hostitele, g_romdisk má po
 * dobu přehrání vlastní kopie.
 */

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "romdisk.h"

#if CFG_HWEXT_HAVE_ROMDISK

#include "cfgmain.h"
#include "main.h"   /* g_sdlapp */
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_paths.h"
#include "baseui/baseui.h"
#include "device_request.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_fw.h"
#include "hw-generic/fdc/fdc.h"


st_ROMDISK g_romdisk;

/** @brief Prvek INI `[ROMDISK] state` (TEXT, "" = klíč v INI není). */
static CFGELM *s_elm_state;
/** @brief Prvek INI `[ROMDISK] base` (KEYWORD F8 / A8). */
static CFGELM *s_elm_base;
/** @brief Prvek INI `[ROMDISK] filepath` (TEXT). */
static CFGELM *s_elm_filepath;
/** @brief Prvek INI `[ROMDISK] mzf_loader` (BOOL, plán R4). */
static CFGELM *s_elm_mzf_loader;
/** @brief INI při startu neneslo klíč `[ROMDISK] state` (rozhodují starší klíče). */
static int s_state_from_legacy;

/**
 * @brief Kolik bajtů souboru se nejvýš čte: hlavička MZF a nejdelší data MZF
 *        (FFFFh) + 1 bajt; obraz bez převodu z toho bere ROMDISK_IMAGE_MAX.
 */
#define ROMDISK_FILE_READ_MAX   ( ROMDISK_MZF_HEADER_SIZE + 0x10000u )

/** @brief Jména stavů pro INI a MCP (index = en_ROMDISK_STATE). */
static const char *const c_state_names[ROMDISK_STATE_COUNT] = { "DISCONNECTED", "CONNECTED", "UNICARD" };


const char *romdisk_state_name ( en_ROMDISK_STATE state ) {
    if ( ( unsigned ) state >= ROMDISK_STATE_COUNT ) return "";
    return c_state_names[state];
}


int romdisk_state_from_name ( const char *name ) {
    if ( !name ) return -1;
    for ( int i = 0; i < ROMDISK_STATE_COUNT; i++ ) {
        if ( !g_ascii_strcasecmp ( name, c_state_names[i] ) ) return i;
    };
    return -1;
}


/**
 * @brief Zamkne stav zařízení, pokud ho volající vlákno ještě nedrží (menu čte pod zámkem).
 * @return true = zámek vzat tady, volající ho po změně odemkne.
 */
static bool romdisk_lock ( void ) {
    const bool took = !device_state_lock_held ( );
    if ( took ) device_state_lock ( );
    return took;
}


/**
 * @brief Zajistí obraz a cestu i bez romdisk_init() (jednotkové testy jádra).
 * @post `image` má ROMDISK_IMAGE_MAX bajtů, `filepath` není NULL.
 */
static void romdisk_ensure_buffers ( void ) {
    if ( !g_romdisk.image ) {
        g_romdisk.image = g_malloc ( ROMDISK_IMAGE_MAX );
        memset ( g_romdisk.image, 0xFF, ROMDISK_IMAGE_MAX );
    };
    if ( !g_romdisk.filepath ) g_romdisk.filepath = g_strdup ( "" );
    if ( ( g_romdisk.base != ROMDISK_BASE_F8 ) && ( g_romdisk.base != ROMDISK_BASE_A8 ) ) g_romdisk.base = ROMDISK_BASE_F8;
}


/**
 * @brief Ohlásí chybu obrazu uživateli (baseui_error()), nebo jen do logu.
 * @param report 1 = uživateli, 0 = log.
 * @param fmt Formát (anglicky, jádro bez lokalizace).
 */
static void romdisk_report ( int report, const char *fmt, ... ) G_GNUC_PRINTF ( 2, 3 );

static void romdisk_report ( int report, const char *fmt, ... ) {
    va_list ap;
    va_start ( ap, fmt );
    char *msg = g_strdup_vprintf ( fmt, ap );
    va_end ( ap );
    if ( report ) baseui_error ( "%s", msg );
    else g_message ( "%s", msg );
    g_free ( msg );
}


/**
 * @brief Obraz připravený mimo živý stav zařízení (romdisk_prepare_image()).
 *
 * Invarianty: `image` je NULL (nic nepřipraveno), nebo má ROMDISK_IMAGE_MAX
 * bajtů a za `size` jsou FFh; `mzf.valid` = 1 jen u obrazu převedeného z MZF.
 * Vlastnictví: `image` patří struktuře, dokud ho nepřevezme
 * romdisk_commit_image(), jinak ho uvolní romdisk_prep_free().
 */
typedef struct st_ROMDISK_PREP {
    uint8_t *image;             /**< Obraz (g_malloc, ROMDISK_IMAGE_MAX bajtů), NULL = žádný. */
    uint32_t size;              /**< Délka obrazu (0 = prázdný). */
    st_ROMDISK_MZF_INFO mzf;    /**< Údaje o MZF, ze kterého obraz vznikl. */
} st_ROMDISK_PREP;


/**
 * @brief Uvolní obraz, který romdisk_commit_image() nepřevzal.
 * @param prep Příprava (smí mít `image` NULL).
 * @post `prep->image` je NULL.
 */
static void romdisk_prep_free ( st_ROMDISK_PREP *prep ) {
    g_free ( prep->image );
    prep->image = NULL;
}


/**
 * @brief Připraví obraz ze souboru do vlastní paměti, živý stav zařízení nemění.
 *
 * Relativní cesta se převede vůči cfg_dir (jako zálohy RAM disků). Soubor
 * MZF (romdisk_image_is_mzf()) se převede na obraz s hlavičkou SRAM
 * (romdisk_image_from_mzf(), s volbou @p mzf_loader se zavaděčem
 * romdisk_image_from_mzf_loader() pro bázi @p base); jiný soubor se vezme
 * tak, jak je (nejvýš ROMDISK_IMAGE_MAX bajtů). Hlášení o převodu jdou do
 * logu, chyby podle @p report.
 * @param filepath Cesta v UTF-8 (relativní vůči cfg_dir nebo absolutní), "" = bez souboru.
 * @param mzf_loader 1 = MZF převést s naším zavaděčem.
 * @param base Báze, pro kterou se zavaděč sestaví (port báze + 1).
 * @param report 1 = chyby ohlásit uživateli (baseui_error()), 0 = jen log.
 * @param prep Výstup; obraz vlastní volající (romdisk_commit_image() nebo romdisk_prep_free()).
 * @return 0 = připraveno (i prázdný obraz bez cesty); -1 = soubor chybí, nejde
 *         přečíst, je prázdný, nebo je to MZF, které nejde převést.
 * @post `prep->image` je vždy alokovaný: při chybě prázdný (FFh, `size` 0,
 *       `mzf` nulové). g_romdisk se nemění.
 * @pre Emu vlákno (čte g_romdisk jen přes parametry, zámek nepotřebuje).
 */
static int romdisk_prepare_image ( const char *filepath, int mzf_loader, unsigned base, int report, st_ROMDISK_PREP *prep ) {
    memset ( prep, 0, sizeof ( *prep ) );
    prep->image = g_malloc ( ROMDISK_IMAGE_MAX );
    memset ( prep->image, 0xFF, ROMDISK_IMAGE_MAX );
    if ( !filepath || !filepath[0] ) return 0;
    char *resolved = ( g_sdlapp && g_sdlapp->paths ) ? sdlapp_paths_resolve_cfg ( g_sdlapp->paths, filepath )
                                                     : g_strdup ( filepath );
    FILE *fp = g_fopen ( resolved, "rb" );
    if ( !fp ) {
        romdisk_report ( report, "ROM Disk: can't open file '%s': %s", resolved, strerror ( errno ) );
        g_free ( resolved );
        return -1;
    };
    uint8_t *buf = g_malloc ( ROMDISK_FILE_READ_MAX );
    size_t n = fread ( buf, 1, ROMDISK_FILE_READ_MAX, fp );
    const int read_err = ferror ( fp ) ? 1 : 0;
    const int longer = ( !read_err && ( n == ROMDISK_FILE_READ_MAX ) && ( fgetc ( fp ) != EOF ) ) ? 1 : 0;
    fclose ( fp );
    int rc = 0;
    if ( read_err ) {
        romdisk_report ( report, "ROM Disk: can't read file '%s'", resolved );
        rc = -1;
    } else if ( n == 0 ) {
        romdisk_report ( report, "ROM Disk: file '%s' is empty", resolved );
        rc = -1;
    } else if ( romdisk_image_is_mzf ( buf, (uint32_t) n, longer ? UINT32_MAX : (uint32_t) n, filepath ) ) {
        uint32_t size = 0;
        st_ROMDISK_MZF_INFO info;
        en_ROMDISK_MZF r = mzf_loader
            ? romdisk_image_from_mzf_loader ( buf, (uint32_t) n, base, prep->image, &size, &info )
            : romdisk_image_from_mzf ( buf, (uint32_t) n, prep->image, &size, &info );
        if ( r != ROMDISK_MZF_OK ) {
            romdisk_report ( report, "ROM Disk: can't use MZF file '%s': %s", resolved, romdisk_image_mzf_error_string ( r ) );
            memset ( prep->image, 0xFF, ROMDISK_IMAGE_MAX );
            rc = -1;
        } else {
            prep->size = size;
            prep->mzf = info;
            if ( info.loader ) {
                g_message ( "ROM Disk: MZF '%s' (%u bytes, load %04Xh, start %04Xh) converted to a ROM disk image "
                            "with a loader at %04Xh", resolved, (unsigned) info.size, (unsigned) info.fstrt,
                            (unsigned) info.fexec, (unsigned) info.loader_addr );
            } else {
                g_message ( "ROM Disk: MZF '%s' (%u bytes, load %04Xh, start %04Xh) converted to a ROM disk image "
                            "with %u padding bytes", resolved, (unsigned) info.size, (unsigned) info.fstrt,
                            (unsigned) info.fexec, (unsigned) info.padding );
            };
            if ( info.ftype != 0x01 ) {
                g_message ( "ROM Disk: MZF '%s' has file type %02Xh, not 01h (machine code); the IPL starts it as "
                            "machine code anyway", resolved, (unsigned) info.ftype );
            };
            if ( info.ignored || longer ) {
                g_message ( "ROM Disk: MZF '%s' is longer than its header says, only the first file is used", resolved );
            };
        };
    } else {
        const size_t used = ( n > ROMDISK_IMAGE_MAX ) ? ROMDISK_IMAGE_MAX : n;
        memcpy ( prep->image, buf, used );
        prep->size = (uint32_t) used;
        if ( ( n > ROMDISK_IMAGE_MAX ) || longer ) {
            g_message ( "ROM Disk: file '%s' is longer than %u bytes, only the first %u bytes are used",
                        resolved, ROMDISK_IMAGE_MAX, ROMDISK_IMAGE_MAX );
        };
    };
    g_free ( buf );
    g_free ( resolved );
    return rc;
}


/**
 * @brief Převezme připravený obraz do živého stavu zařízení.
 * @param prep Příprava s alokovaným obrazem; obraz přejde na g_romdisk.
 * @post `g_romdisk.image`, `image_size` a `mzf` z přípravy, ukazatel 0,
 *       původní obraz uvolněný; `prep->image` je NULL.
 * @pre Emu vlákno pod device_state_lock() (UI čte obraz pod zámkem).
 */
static void romdisk_commit_image ( st_ROMDISK_PREP *prep ) {
    g_free ( g_romdisk.image );
    g_romdisk.image = prep->image;
    g_romdisk.image_size = prep->size;
    g_romdisk.mzf = prep->mzf;
    g_romdisk.pointer = 0;
    prep->image = NULL;
}


/**
 * @brief Načte obraz ze souboru `g_romdisk.filepath` do `g_romdisk.image`.
 *
 * Příprava (romdisk_prepare_image()) s aktuální volbou zavaděče a bází,
 * pak převzetí (romdisk_commit_image()) i při chybě: bez souboru nebo
 * s chybou zůstane obraz prázdný (FFh).
 * @param report 1 = chyby ohlásit uživateli (baseui_error()), 0 = jen log.
 * @return 0 = načteno (i bez cesty); -1 = soubor chybí, nejde přečíst, je
 *         prázdný, nebo je to MZF, které nejde převést.
 * @post `image_size` = délka obrazu (0 při chybě), zbytek obrazu FFh,
 *       ukazatel 0, `mzf` vyplněné jen u převedeného MZF.
 * @pre Emu vlákno pod device_state_lock() (volající ho drží).
 */
static int romdisk_load_image ( int report ) {
    romdisk_ensure_buffers ( );
    st_ROMDISK_PREP prep;
    const int rc = romdisk_prepare_image ( g_romdisk.filepath, g_romdisk.mzf_loader, g_romdisk.base, report, &prep );
    romdisk_commit_image ( &prep );
    return rc;
}


/**
 * @brief Nastaví stav bez kontroly obrazu (romdisk_set_state(), romdisk_set_file()).
 * @param state Platný stav.
 * @post Stav, ukazatel 0, prvek INI `[ROMDISK] state` a volba karty (unicard_set_boot_srom()).
 */
static void romdisk_apply_state ( en_ROMDISK_STATE state ) {
    const bool took = romdisk_lock ( );
    g_romdisk.state = state;
    g_romdisk.pointer = 0;
    if ( s_elm_state ) cfgelement_set_text_value ( s_elm_state, (char*) romdisk_state_name ( state ) );
    if ( took ) device_state_unlock ( );
    /* zavádění kartou platí od příštího resetu MZ (boot_srom_active) */
    unicard_set_boot_srom ( state == ROMDISK_STATE_UNICARD );
}


/**
 * @brief Zapíše cestu do stavu a do prvku INI.
 * @param path Cesta (NULL = "").
 */
static void romdisk_store_path ( const char *path ) {
    char *copy = g_strdup ( path ? path : "" );
    g_free ( g_romdisk.filepath );
    g_romdisk.filepath = copy;
    if ( s_elm_filepath ) cfgelement_set_text_value ( s_elm_filepath, g_romdisk.filepath );
}


int romdisk_unicard_available ( void ) {
    const st_UNICARD_FW_DESC *fw = unicard_get_fw ( );
    return ( UNICARD_TEST_IS_CONNECTED && fw && fw->card_boot_loader ) ? 1 : 0;
}


int romdisk_set_state ( en_ROMDISK_STATE state ) {
    if ( ( unsigned ) state >= ROMDISK_STATE_COUNT ) return -1;
    if ( state == ROMDISK_STATE_CONNECTED ) {
        /* obraz uživatele znovu ze souboru (mohl se mezitím změnit); bez něj Connected nejde */
        const bool took = romdisk_lock ( );
        romdisk_ensure_buffers ( );
        int usable = 0;
        if ( !g_romdisk.filepath[0] ) {
            (void) romdisk_load_image ( 0 );
            g_message ( "ROM Disk: can't connect without an image file, select the file first" );
        } else {
            usable = ( ( romdisk_load_image ( 1 ) == 0 ) && g_romdisk.image_size ) ? 1 : 0;
        };
        const bool was_connected = ( g_romdisk.state == ROMDISK_STATE_CONNECTED );
        if ( took ) device_state_unlock ( );
        if ( !usable ) {
            /* Connected s obrazem, který zmizel: odpojit (Connected bez obrazu nemá smysl) */
            if ( was_connected ) romdisk_apply_state ( ROMDISK_STATE_DISCONNECTED );
            return -2;
        };
    };
    romdisk_apply_state ( state );
    return 0;
}


int romdisk_set_base ( unsigned base ) {
    if ( ( base != ROMDISK_BASE_F8 ) && ( base != ROMDISK_BASE_A8 ) ) return -1;
    if ( g_romdisk.base == base ) {
        /* stejná báze: obraz ani ukazatel se nemění, jen INI (báze za běhu
         * se od INI může lišit - snapshot ji nastavuje bez zápisu do INI) */
        const bool took = romdisk_lock ( );
        if ( s_elm_base ) cfgelement_set_keyword_value ( s_elm_base, (int) base );
        if ( took ) device_state_unlock ( );
        return 0;
    };
    /* Zavaděč čte z báze + 1: obraz se zavaděčem se pro novou bázi sestaví
     * znovu ze souboru, mimo živý stav. Surový obraz a MZF bez zavaděče na
     * bázi nezávisí: jen mapování portů, soubor se nečte, ukazatel zůstane.
     * Emu vlákno je jediný zapisovatel g_romdisk, čtení bez zámku stačí. */
    st_ROMDISK_PREP prep;
    memset ( &prep, 0, sizeof ( prep ) );
    if ( g_romdisk.mzf.valid && g_romdisk.mzf.loader ) {
        const bool connected = ( g_romdisk.state == ROMDISK_STATE_CONNECTED );
        if ( romdisk_prepare_image ( g_romdisk.filepath, g_romdisk.mzf_loader, base, connected ? 1 : 0, &prep ) != 0 ) {
            if ( connected ) {
                /* zařízení beze změny: tentýž obraz na původních portech a z téže pozice */
                romdisk_prep_free ( &prep );
                g_message ( "ROM Disk: the base stays %02Xh, the image with the loader can't be rebuilt for %02Xh",
                            g_romdisk.base, base );
                return -2;
            };
            /* Mimo CONNECTED porty nikdo nečte: báze se změní a převezme se
             * prázdný obraz z přípravy (jako před etapou 3). Obraz se sestaví
             * při připojení (romdisk_set_state() i romdisk_snapshot_apply()
             * prázdný obraz znovu načtou pro aktuální bázi); starý obraz se
             * zavaděčem pro jinou bázi by snapshot do CONNECTED převzal. */
            g_message ( "ROM Disk: the image with the loader can't be rebuilt for base %02Xh now, "
                        "it is rebuilt when the ROM Disk is connected", base );
        };
    };
    const bool took = romdisk_lock ( );
    if ( prep.image ) romdisk_commit_image ( &prep );
    g_romdisk.base = base;
    if ( s_elm_base ) cfgelement_set_keyword_value ( s_elm_base, (int) base );
    if ( took ) device_state_unlock ( );
    return 0;
}


int romdisk_set_mzf_loader ( int on ) {
    const bool took = romdisk_lock ( );
    romdisk_ensure_buffers ( );
    g_romdisk.mzf_loader = on ? 1 : 0;
    if ( s_elm_mzf_loader ) cfgelement_set_bool_value ( s_elm_mzf_loader, g_romdisk.mzf_loader );
    char *path = g_strdup ( g_romdisk.filepath );
    if ( took ) device_state_unlock ( );
    /* obraz znovu ze souboru s novou volbou; nepoužitelný soubor Connected odpojí */
    const int rc = romdisk_set_file ( path );
    g_free ( path );
    return rc;
}


int romdisk_set_file ( const char *path ) {
    const bool took = romdisk_lock ( );
    romdisk_store_path ( path );
    int rc = romdisk_load_image ( 1 );
    const bool drop = ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) && ( ( rc != 0 ) || !g_romdisk.image_size );
    if ( took ) device_state_unlock ( );
    if ( drop ) {
        g_message ( "ROM Disk: no usable image file, the ROM Disk is disconnected" );
        romdisk_apply_state ( ROMDISK_STATE_DISCONNECTED );
    };
    return rc;
}


/**
 * @brief Patří port bázi ROM disku? Vrací pozici v bázi.
 * @param port_lsb Dolní bajt adresy.
 * @return 0, 1, 2 = báze, báze + 1, báze + 2; -1 = jiný port.
 */
static int romdisk_port_offset ( unsigned port_lsb ) {
    if ( ( port_lsb < g_romdisk.base ) || ( port_lsb > g_romdisk.base + 2 ) ) return -1;
    return (int) ( port_lsb - g_romdisk.base );
}


int romdisk_port_is_mapped ( unsigned port_lsb ) {
    return ( ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) && ( romdisk_port_offset ( port_lsb & 0xFF ) >= 0 ) ) ? 1 : 0;
}


/**
 * @brief Převede výsledek karty na výsledek ROM disku.
 * @param r Výsledek unicard_port_read_ex() / unicard_port_write_ex().
 * @return Odpovídající en_ROMDISK_PORT.
 */
static en_ROMDISK_PORT romdisk_from_card ( en_UNICARD_FW_PORT r ) {
    switch ( r ) {
        case UNICARD_FW_PORT_DATA: return ROMDISK_PORT_DATA;
        case UNICARD_FW_PORT_NO_DATA: return ROMDISK_PORT_NO_DATA;
        default: return ROMDISK_PORT_NOT_MINE;
    };
}


en_ROMDISK_PORT romdisk_port_read ( uint16_t addr, uint8_t *data ) {
    const unsigned lsb = addr & 0xFF;
    if ( ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) && g_romdisk.image ) {
        switch ( romdisk_port_offset ( lsb ) ) {
            case 0:
                /* REWIND (hw/22-ramdisk.md, oddíl SRAM); data nebudí [neověřeno] */
                g_romdisk.pointer = 0;
                return ROMDISK_PORT_NO_DATA;
            case 1:
                *data = g_romdisk.image[g_romdisk.pointer++];
                return ROMDISK_PORT_DATA;
            default:
                return ROMDISK_PORT_NOT_MINE;
        };
    };
    if ( g_romdisk.state == ROMDISK_STATE_UNICARD ) {
        if ( ( lsb == 0xA8 ) || ( lsb == 0xA9 ) || ( lsb == 0xF8 ) || ( lsb == 0xF9 ) ) {
            uint8_t d = 0;
            en_ROMDISK_PORT r = romdisk_from_card ( unicard_port_read_ex ( addr, &d ) );
            if ( r == ROMDISK_PORT_DATA ) *data = d;
            return r;
        };
    };
    return ROMDISK_PORT_NOT_MINE;
}


en_ROMDISK_PORT romdisk_port_write ( uint16_t addr, uint8_t data ) {
    const unsigned lsb = addr & 0xFF;
    if ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) {
        if ( romdisk_port_offset ( lsb ) == 2 ) {
            /* ROM: zápis bez účinku, ukazatel dál jako u typu ROM MZ-1R18 [neověřeno] */
            g_romdisk.pointer++;
            return ROMDISK_PORT_NO_DATA;
        };
        return ROMDISK_PORT_NOT_MINE;
    };
    if ( ( g_romdisk.state == ROMDISK_STATE_UNICARD ) && ( lsb == 0xFA ) ) {
        return romdisk_from_card ( unicard_port_write_ex ( addr, data ) );
    };
    return ROMDISK_PORT_NOT_MINE;
}


int romdisk_unicard_ini_hook ( int ini_boot_srom ) {
    if ( s_state_from_legacy && ini_boot_srom ) {
        if ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) {
            g_message ( "ROM Disk: INI has both MZ-1R18 type ROM and [UNICARD] boot_srom = 1; the ROM Disk is set to Unicard" );
        };
        g_romdisk.state = ROMDISK_STATE_UNICARD;
        g_romdisk.pointer = 0;
        if ( s_elm_state ) cfgelement_set_text_value ( s_elm_state, (char*) romdisk_state_name ( g_romdisk.state ) );
        /* dřív s boot_srom karta skrývala i prázdnou mechaniku A před IPL */
        unicard_set_fdc_hide_empty ( 1 );
    };
    s_state_from_legacy = 0;
    return ( g_romdisk.state == ROMDISK_STATE_UNICARD ) ? 1 : 0;
}


/**
 * @brief ROM disk hostitele uschovaný po dobu přehrání záznamu vstupů.
 *
 * Invarianty: `active` = romdisk_replay_begin() proběhl a romdisk_replay_end()
 * ještě ne; pak `image` a `filepath` vlastní úschova (g_romdisk má vlastní
 * kopie). `deployed` = g_romdisk.image je obraz ze záznamu, soubor se nečte.
 */
static struct {
    bool active;                /**< Úschova platí. */
    bool deployed;              /**< Nasazený obraz je ze záznamu (romdisk_snapshot_apply() nečte soubor). */
    uint8_t *image;             /**< Obraz hostitele (ROMDISK_IMAGE_MAX bajtů). */
    uint32_t image_size;        /**< Délka obrazu hostitele. */
    st_ROMDISK_MZF_INFO mzf;    /**< Údaje o MZF hostitele. */
    char *filepath;             /**< Cesta hostitele. */
    en_ROMDISK_STATE state;     /**< Stav hostitele. */
    unsigned base;              /**< Báze hostitele. */
    uint16_t pointer;           /**< Ukazatel hostitele. */
    int mzf_loader;             /**< Volba zavaděče hostitele. */
    int boot_srom;              /**< st_UNICARD.boot_srom hostitele. */
} s_replay_host;


int romdisk_replay_begin ( const uint8_t *data, uint32_t size, const char *name ) {
    if ( data && ( size > ROMDISK_IMAGE_MAX ) ) return -1;
    const bool took = romdisk_lock ( );
    romdisk_ensure_buffers ( );
    if ( !s_replay_host.active ) {
        /* hostitel jde do úschovy celý, g_romdisk dostane vlastní kopie */
        s_replay_host.image = g_romdisk.image;
        s_replay_host.image_size = g_romdisk.image_size;
        s_replay_host.mzf = g_romdisk.mzf;
        s_replay_host.filepath = g_romdisk.filepath;
        s_replay_host.state = g_romdisk.state;
        s_replay_host.base = g_romdisk.base;
        s_replay_host.pointer = g_romdisk.pointer;
        s_replay_host.mzf_loader = g_romdisk.mzf_loader;
        s_replay_host.boot_srom = g_unicard.boot_srom;
        s_replay_host.active = true;
        g_romdisk.image = NULL;
        g_romdisk.filepath = NULL;
    } else {
        /* restart přehrání: úschova zůstává, jen nový obraz */
        g_free ( g_romdisk.image );
        g_free ( g_romdisk.filepath );
    };
    if ( data ) {
        g_romdisk.image = g_malloc ( ROMDISK_IMAGE_MAX );
        memset ( g_romdisk.image, 0xFF, ROMDISK_IMAGE_MAX );
        if ( size ) memcpy ( g_romdisk.image, data, size );
        g_romdisk.image_size = size;
        memset ( &g_romdisk.mzf, 0, sizeof ( g_romdisk.mzf ) );
        g_romdisk.filepath = g_strdup ( name ? name : "" );
        s_replay_host.deployed = true;
    } else {
        g_romdisk.image = g_memdup2 ( s_replay_host.image, ROMDISK_IMAGE_MAX );
        g_romdisk.image_size = s_replay_host.image_size;
        g_romdisk.mzf = s_replay_host.mzf;
        g_romdisk.filepath = g_strdup ( s_replay_host.filepath );
        s_replay_host.deployed = false;
    };
    g_romdisk.pointer = 0;
    if ( took ) device_state_unlock ( );
    return 0;
}


void romdisk_replay_end ( void ) {
    if ( !s_replay_host.active ) return;
    const bool took = romdisk_lock ( );
    g_free ( g_romdisk.image );
    g_free ( g_romdisk.filepath );
    g_romdisk.image = s_replay_host.image;
    g_romdisk.image_size = s_replay_host.image_size;
    g_romdisk.mzf = s_replay_host.mzf;
    g_romdisk.filepath = s_replay_host.filepath;
    g_romdisk.state = s_replay_host.state;
    g_romdisk.base = s_replay_host.base;
    g_romdisk.pointer = s_replay_host.pointer;
    g_romdisk.mzf_loader = s_replay_host.mzf_loader;
    g_unicard.boot_srom = s_replay_host.boot_srom;
    memset ( &s_replay_host, 0, sizeof ( s_replay_host ) );
    if ( took ) device_state_unlock ( );
}


bool romdisk_replay_deployed ( void ) {
    return s_replay_host.active && s_replay_host.deployed;
}


void romdisk_snapshot_apply ( unsigned state, unsigned base, unsigned pointer, int mzf_loader ) {
    if ( state >= ROMDISK_STATE_COUNT ) state = ROMDISK_STATE_DISCONNECTED;
    if ( ( base != ROMDISK_BASE_F8 ) && ( base != ROMDISK_BASE_A8 ) ) base = ROMDISK_BASE_F8;
    const bool took = romdisk_lock ( );
    romdisk_ensure_buffers ( );
    /* obraz závisí na volbě zavaděče a u zavaděče i na bázi (plán R4);
     * obraz nasazený ze záznamu vstupů se ze souboru nikdy nečte */
    const int loader = ( mzf_loader < 0 ) ? g_romdisk.mzf_loader : ( mzf_loader ? 1 : 0 );
    const bool deployed = romdisk_replay_deployed ( );
    const bool rebuild = !deployed && g_romdisk.filepath[0]
        && ( ( loader != g_romdisk.mzf_loader ) || ( ( base != g_romdisk.base ) && g_romdisk.mzf.valid && g_romdisk.mzf.loader ) );
    g_romdisk.mzf_loader = loader;
    g_romdisk.base = base;
    if ( rebuild || ( !deployed && ( state == ROMDISK_STATE_CONNECTED ) && ( g_romdisk.state != ROMDISK_STATE_CONNECTED )
                      && !g_romdisk.image_size ) ) {
        (void) romdisk_load_image ( 0 );
    };
    g_romdisk.state = (en_ROMDISK_STATE) state;
    g_romdisk.pointer = (uint16_t) pointer;
    g_unicard.boot_srom = ( state == ROMDISK_STATE_UNICARD ) ? 1 : 0;
    if ( took ) device_state_unlock ( );
}


/**
 * @brief Uvidí IPL po resetu řadič FDC dřív než ROM disk? (plán R3)
 *
 * `@???FD` (0E8D5h) zapíše 0A5h do registru stopy na 0D9h a čte ho zpět:
 * odpoví jen připojený FDC0 (mz800_iorq.c; bez něj čte IPL ducha sběrnice),
 * a ten může karta Unicard 0.37 skrýt (unicard_fdc_ipl_hide_predict()).
 * @return en_ROMDISK_FDC.
 * @pre Emu vlákno, nebo vlákno UI pod device_state_lock().
 */
static en_ROMDISK_FDC romdisk_ipl_fdc ( void ) {
#if CFG_HWEXT_HAVE_FDC
    if ( !FDC_TEST_WD279X_CONNECTED ) return ROMDISK_FDC_NONE;
    switch ( unicard_fdc_ipl_hide_predict ( ) ) {
        case 1: return ROMDISK_FDC_HIDDEN;
        case -1: return ROMDISK_FDC_UNKNOWN;
        default: return ROMDISK_FDC_SEEN;
    };
#else
    return ROMDISK_FDC_NONE;
#endif
}


void romdisk_diagnose ( st_ROMDISK_DIAG *d ) {
    romdisk_image_diagnose ( g_romdisk.image, g_romdisk.image ? g_romdisk.image_size : 0, ROMDISK_IMAGE_MAX, g_romdisk.base, d );
    romdisk_image_apply_fdc ( d, romdisk_ipl_fdc ( ) );
}


void romdisk_init ( void ) {
    memset ( &g_romdisk, 0, sizeof ( g_romdisk ) );
    g_romdisk.image = g_malloc ( ROMDISK_IMAGE_MAX );
    memset ( g_romdisk.image, 0xFF, ROMDISK_IMAGE_MAX );
    g_romdisk.filepath = g_strdup ( "" );
    g_romdisk.base = ROMDISK_BASE_F8;
    g_romdisk.state = ROMDISK_STATE_DISCONNECTED;

    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, "ROMDISK" );
    /* "" = klíč v INI není: o stavu rozhodnou starší klíče (popis souboru) */
    s_elm_state = cfgmodule_register_new_element ( cmod, "state", CFGENTYPE_TEXT, "" );
    s_elm_base = cfgmodule_register_new_element ( cmod, "base", CFGENTYPE_KEYWORD, ROMDISK_BASE_F8,
                                                  ROMDISK_BASE_F8, "F8",
                                                  ROMDISK_BASE_A8, "A8",
                                                  -1 );
    s_elm_filepath = cfgmodule_register_new_element ( cmod, "filepath", CFGENTYPE_TEXT, "" );
    s_elm_mzf_loader = cfgmodule_register_new_element ( cmod, "mzf_loader", CFGENTYPE_BOOL, 0 );
    cfgmodule_parse ( cmod );
    g_romdisk.mzf_loader = cfgelement_get_bool_value ( s_elm_mzf_loader ) ? 1 : 0;

    g_romdisk.base = (unsigned) cfgelement_get_keyword_value ( s_elm_base );
    if ( ( g_romdisk.base != ROMDISK_BASE_F8 ) && ( g_romdisk.base != ROMDISK_BASE_A8 ) ) g_romdisk.base = ROMDISK_BASE_F8;
    romdisk_store_path ( cfgelement_get_text_value ( s_elm_filepath ) );

    const char *ini_state = cfgelement_get_text_value ( s_elm_state );
    char *legacy_rom = ramdisk_take_legacy_rom_path ( );
    if ( ini_state && ini_state[0] ) {
        int st = romdisk_state_from_name ( ini_state );
        if ( st < 0 ) {
            g_warning ( "ROM Disk: invalid [ROMDISK] state '%s', using DISCONNECTED", ini_state );
            st = ROMDISK_STATE_DISCONNECTED;
        };
        g_romdisk.state = (en_ROMDISK_STATE) st;
        s_state_from_legacy = 0;
    } else {
        s_state_from_legacy = 1;
        if ( legacy_rom ) {
            /* MZ-1R18 typu ROM ze staršího INI: ROM Disk se stejným souborem na 0F8h */
            g_message ( "ROM Disk: converting MZ-1R18 type ROM from INI to ROM Disk '%s' on 0F8h", legacy_rom );
            g_romdisk.state = ROMDISK_STATE_CONNECTED;
            g_romdisk.base = ROMDISK_BASE_F8;
            cfgelement_set_keyword_value ( s_elm_base, (int) g_romdisk.base );
            romdisk_store_path ( legacy_rom );
        };
    };
    g_free ( legacy_rom );
    const int load_rc = romdisk_load_image ( 0 );
    if ( ( g_romdisk.state == ROMDISK_STATE_CONNECTED ) && ( load_rc || !g_romdisk.image_size ) ) {
        /* Connected jen se souborem (plán R2): bez něj by IPL pokračoval Quick Diskem */
        g_message ( "ROM Disk: [ROMDISK] state = CONNECTED without a usable image file ('%s'), using DISCONNECTED",
                    g_romdisk.filepath );
        g_romdisk.state = ROMDISK_STATE_DISCONNECTED;
    };
    cfgelement_set_text_value ( s_elm_state, (char*) romdisk_state_name ( g_romdisk.state ) );
    /* [UNICARD] boot_srom ze staršího INI rozhodne unicard_init() */
    unicard_set_boot_srom_ini_hook ( romdisk_unicard_ini_hook );
}


void romdisk_exit ( void ) {
    romdisk_replay_end ( );
    g_free ( g_romdisk.image );
    g_romdisk.image = NULL;
    g_free ( g_romdisk.filepath );
    g_romdisk.filepath = NULL;
}

#endif /* CFG_HWEXT_HAVE_ROMDISK */
